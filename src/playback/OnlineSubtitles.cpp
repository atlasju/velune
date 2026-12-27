#include "OnlineSubtitles.h"
#include "Preferences.h"
#include "SubtitleDocument.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFutureWatcher>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>
#include <QtConcurrentRun>

using namespace Qt::StringLiterals;
using namespace SubtitleMatch;

namespace {
const auto automaticKey = u"playback/onlineSubtitles"_s;
constexpr int MaxDocument = 4 * 1024 * 1024;
constexpr int MaxResponse = 512 * 1024;

QString cacheRoot()
{
    const QString base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    return base.isEmpty() ? QString{} : base + u"/subtitles/"_s;
}

// A choice points to immutable content. Trying a second candidate cannot replace
// an mpv track that is still in use, or change a previous choice on failure.
QString choicePath(const Fingerprint &id, const QString &language)
{
    const QString root = cacheRoot();
    if (id.cacheKey.isEmpty() || root.isEmpty())
        return {};
    return root + QString::fromLatin1(QCryptographicHash::hash(id.cacheKey + language.toUtf8(),
                                        QCryptographicHash::Sha256).toHex()) + u".choice"_s;
}

QString contentName(const SubtitleDocument::Result &doc)
{
    return u"Velune-"_s + QString::fromLatin1(QCryptographicHash::hash(doc.utf8,
             QCryptographicHash::Sha256).toHex()) + u'.' + doc.extension;
}

bool writeFile(const QString &path, const QByteArray &data)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

struct Cached {
    Fingerprint id;
    QString path;
    QString language;
};

Cached identify(const Media &media, bool automatic)
{
    Cached cached{fingerprint(media.path)};
    if (!automatic)
        return cached;
    const QString choice = choicePath(cached.id, media.language);
    QFile index(choice);
    if (choice.isEmpty() || !index.open(QIODevice::ReadOnly))
        return cached;
    const QString name = QString::fromLatin1(index.read(100));
    static const QRegularExpression valid(uR"(^Velune-[0-9a-f]{64}\.(?:srt|vtt|ass|ssa)$)"_s);
    if (!valid.match(name).hasMatch())
        return cached;
    QFile file(cacheRoot() + name);
    if (!file.open(QIODevice::ReadOnly) || file.size() > MaxDocument)
        return cached;
    const auto doc = SubtitleDocument::inspect(file.read(MaxDocument + 1), media.duration);
    if (!doc.utf8.isEmpty() && contentName(doc) == name) {
        cached.path = file.fileName();
        cached.language = doc.bilingualChinese.isEmpty() ? doc.language : media.language;
    }
    return cached;
}

void remember(const QString &choice, const QString &path)
{
    if (choice.isEmpty())
        return;
    writeFile(choice, QFileInfo(path).fileName().toLatin1());
    // Bound the local cache, including stale choices left by replaced files.
    const QDir dir(cacheRoot());
    qint64 bytes = 0;
    int count = 0;
    const auto files = dir.entryInfoList({u"Velune-*.*"_s, u"*.choice"_s}, QDir::Files | QDir::NoSymLinks, QDir::Time);
    for (const auto &file : files) {
        bytes += file.size();
        if ((++count > 1024 || bytes > 64 * 1024 * 1024)
            && file.filePath() != path && file.filePath() != choice)
            QFile::remove(file.filePath());
    }
}

bool reliable(const SubtitleDocument::Result &doc, const Candidate &candidate, const Media &media)
{
    if (media.duration <= 0 || doc.cues < std::min(12, int(media.duration / 30) + 1)
        || doc.lastEnd < media.duration * 0.65 || doc.lastEnd > media.duration + 3)
        return false;
    const auto &wanted = media.language;
    if (wanted.isEmpty())
        return true;
    if (!doc.bilingualChinese.isEmpty())
        return wanted == u"en" || wanted == u"zh" || wanted == doc.bilingualChinese;
    if (wanted.startsWith(u"zh") && doc.language.startsWith(u"zh"))
        return wanted == u"zh" || doc.language == wanted
            || (doc.language == u"zh" && candidate.languages.contains(wanted));
    if (!doc.language.isEmpty())
        return doc.language == wanted;
    return candidate.languages.contains(wanted) && !wanted.startsWith(u"zh") && wanted != u"en";
}
}

OnlineSubtitles::OnlineSubtitles(QNetworkAccessManager *network)
    : m_network(network), m_automatic(Preferences().value(automaticKey, false).toBool())
{
}

OnlineSubtitles::~OnlineSubtitles()
{
    stop();
}

QString OnlineSubtitles::query() const
{
    return SubtitleMatch::query(QFileInfo(m_media.path).completeBaseName());
}

QVariantList OnlineSubtitles::results() const
{
    QVariantList rows;
    for (const Candidate &c : m_candidates) {
        QStringList details{c.source == Source::Shooter ? tr("Shooter") : tr("Xunlei"),
                            c.source == Source::Title ? tr("Title only") : tr("File fingerprint"),
                            c.format.toUpper()};
        if (!c.languages.isEmpty())
            details << c.languages.join(u" + "_s);
        if (c.end > 0)
            details << u"%1:%2"_s.arg(int(c.end / 60)).arg(int(c.end) % 60, 2, 10, u'0');
        rows << QVariantMap{{u"title"_s, c.title.isEmpty() ? tr("Subtitle %1").arg(rows.size() + 1) : c.title},
                            {u"detail"_s, details.join(u" · "_s)}, {u"current"_s, c.url == m_current}};
    }
    return rows;
}

void OnlineSubtitles::setAutomatic(bool enabled)
{
    if (enabled == m_automatic)
        return;
    m_automatic = enabled;
    Preferences().setValue(automaticKey, enabled);
    emit automaticChanged();
    if (!enabled && m_autoRun && m_busy)
        cancel();
    if (enabled && available() && m_allowAutomatic && !m_busy)
        start(true);
}

void OnlineSubtitles::setMedia(const Media &media, bool allowAutomatic)
{
    stop();
    m_media = media;
    m_allowAutomatic = allowAutomatic;
    m_current = QUrl{};
    m_candidates.clear();
    m_id = {};
    setState({});
    emit resultsChanged();
    emit mediaChanged();
    if (available() && m_automatic && allowAutomatic)
        start(true);
}

void OnlineSubtitles::selectionChanged()
{
    m_allowAutomatic = false;
    stop();
    m_current = QUrl{};
    setState({});
    emit resultsChanged();
}

void OnlineSubtitles::stop()
{
    ++m_ticket;
    for (auto *reply : std::exchange(m_replies, {})) {
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    m_staged.clear();
}

void OnlineSubtitles::cancel()
{
    stop();
    setState(tr("Cancelled."));
}

void OnlineSubtitles::setState(const QString &message, bool busy)
{
    m_busy = busy;
    m_status = message;
    emit stateChanged();
}

void OnlineSubtitles::search(const QString &keywords)
{
    if (!available() || m_busy)
        return;
    auto term = keywords.simplified().left(160);
    if (term.isEmpty())
        term = query();
    if (term.contains(u'/') || term.contains(u'\\') || term.contains(u"://") || term.contains(u'\0')) {
        setState(tr("Enter a title without a path or URL."));
        return;
    }
    start(false, term);
}

void OnlineSubtitles::start(bool automatic, const QString &keywords)
{
    stop();
    m_autoRun = automatic;
    m_candidates.clear();
    m_pending = 1; // File identification may still be running when the title search returns.
    m_index = -1;
    m_attempted.clear();
    m_successes = 0;
    emit resultsChanged();
    setState(tr("Searching for subtitles…"), true);
    if (!keywords.isEmpty())
        lookup(Source::Title, QUrl::toPercentEncoding(keywords));
    auto *watcher = new QFutureWatcher<Cached>(this);
    connect(watcher, &QFutureWatcher<Cached>::finished, this, [this, watcher, ticket = m_ticket] {
        watcher->deleteLater();
        if (!active(ticket))
            return;
        const Cached cached = watcher->result();
        m_id = cached.id;
        if (!cached.path.isEmpty()) {
            stage(cached.path, cached.language);
            return;
        }
        if (!m_id.cid.isEmpty()) {
            lookup(Source::Thunder, m_id.cid);
            if (m_media.language.isEmpty() || m_media.language.startsWith(u"zh") || m_media.language == u"en")
                lookup(Source::Shooter, m_id.shooter);
        }
        finishLookup();
    });
    watcher->setFuture(QtConcurrent::run(identify, m_media, automatic));
}

void OnlineSubtitles::request(const QUrl &url, const QByteArray &body, int limit,
                              std::function<void(QByteArray)> done)
{
    if (!m_network)
        m_network = new QNetworkAccessManager(this);
    QNetworkRequest req(url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    req.setRawHeader("User-Agent", "Velune/" + QCoreApplication::applicationVersion().toLatin1());
    if (!body.isEmpty())
        req.setHeader(QNetworkRequest::ContentTypeHeader, u"application/x-www-form-urlencoded"_s);
    auto *reply = body.isEmpty() ? m_network->get(req) : m_network->post(req, body);
    m_replies << reply;
    reply->setReadBufferSize(limit + 1);
    QTimer::singleShot(limit == MaxResponse ? 4500 : 8000, reply, &QNetworkReply::abort);
    connect(reply, &QNetworkReply::readyRead, this, [reply, limit] {
        if (reply->bytesAvailable() > limit)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, limit, ticket = m_ticket, done = std::move(done)] {
        m_replies.removeOne(reply);
        reply->deleteLater();
        if (!active(ticket))
            return;
        const bool ok = reply->error() == QNetworkReply::NoError && reply->bytesAvailable() <= limit
            && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200;
        done(ok ? reply->read(limit + 1) : QByteArray{});
    });
}

void OnlineSubtitles::lookup(Source source, const QByteArray &key)
{
    ++m_pending;
    QUrl url;
    QByteArray body;
    if (source == Source::Shooter) {
        url = QUrl(u"https://www.shooter.cn/api/subapi.php"_s);
        body = "format=json&pathinfo=video.mkv&filehash=" + key.toPercentEncoding()
            + (m_media.language == u"en" ? "&lang=eng" : "&lang=chn");
    } else {
        url = QUrl::fromEncoded("https://api-shoulei-ssl.xunlei.com/oracle/subtitle?"
            + QByteArray(source == Source::Title ? "name=" : "cid=") + key);
    }
    request(url, body, MaxResponse, [this, source](const QByteArray &response) {
        if (parse(source, response, m_media, m_candidates))
            ++m_successes;
        finishLookup();
    });
}

void OnlineSubtitles::finishLookup()
{
    --m_pending;
    // A slow second service must not delay a usable fingerprint hit. While a
    // download is in progress, append late candidates without moving its index.
    if (m_index >= 0)
        return;
    if (m_pending > 0) {
        if (m_autoRun && !m_candidates.isEmpty()) {
            const auto ticket = m_ticket;
            QTimer::singleShot(200, this, [this, ticket] {
                if (active(ticket) && m_pending && m_index < 0)
                    tryNext();
            });
        }
        return;
    }
    if (m_autoRun && !m_candidates.isEmpty()) {
        tryNext();
        return;
    }
    rank(m_candidates);
    emit resultsChanged();
    if (!m_successes)
        setState(tr("Subtitle services unavailable. Retry later."));
    else if (m_candidates.isEmpty())
        setState(tr("No compatible results. Try another title or year."));
    else
        setState(tr("Choose a subtitle. Title matches may need a timing adjustment."));
}

void OnlineSubtitles::tryNext()
{
    rank(m_candidates);
    m_index = -1;
    emit resultsChanged();
    for (int i = 0; i < m_candidates.size() && m_attempted.size() < 3; ++i) {
        const auto &c = m_candidates.at(i);
        if (c.automatic && !m_attempted.contains(c.url)) {
            m_attempted.insert(c.url);
            download(i);
            return;
        }
    }
    if (m_pending)
        return;
    setState(tr("No reliable automatic match. Choose a result or search by title."));
}

void OnlineSubtitles::choose(int index)
{
    if (m_busy || index < 0 || index >= m_candidates.size())
        return;
    stop();
    m_autoRun = false;
    download(index);
}

void OnlineSubtitles::download(int index)
{
    m_index = index;
    const auto candidate = m_candidates.at(index);
    setState(tr("Checking subtitle language and timing…"), true);
    request(candidate.url, {}, MaxDocument, [this, candidate](const QByteArray &data) {
        auto *watcher = new QFutureWatcher<SubtitleDocument::Result>(this);
        connect(watcher, &QFutureWatcher<SubtitleDocument::Result>::finished, this,
                [this, watcher, candidate, ticket = m_ticket] {
            watcher->deleteLater();
            if (!active(ticket))
                return;
            const auto doc = watcher->result();
            if (doc.utf8.isEmpty() || (m_autoRun && !reliable(doc, candidate, m_media))) {
                failed();
                return;
            }
            const auto root = cacheRoot();
            const auto path = root + contentName(doc);
            if (root.isEmpty() || !QDir().mkpath(root) || !writeFile(path, doc.utf8)) {
                setState(tr("Cannot write the subtitle cache."));
                return;
            }
            const auto tag = doc.language.isEmpty() ? candidate.languages.value(0) : doc.language;
            stage(path, doc.bilingualChinese.isEmpty() ? tag
                       : m_media.language == u"en" ? m_media.language : doc.bilingualChinese);
        });
        watcher->setFuture(QtConcurrent::run(SubtitleDocument::inspect, data, m_media.duration, candidate.delayMs));
    });
}

void OnlineSubtitles::stage(const QString &file, const QString &language)
{
    m_staged = file;
    emit loadRequested(file, language, m_ticket);
}

void OnlineSubtitles::failed()
{
    if (m_autoRun && m_index >= 0)
        tryNext();
    else
        setState(tr("Could not load this subtitle. Try another result."));
}

void OnlineSubtitles::loaded(quint64 ticket, bool success)
{
    if (!active(ticket) || m_staged.isEmpty())
        return;
    if (!success) {
        failed();
        return;
    }
    m_allowAutomatic = false;
    if (m_index >= 0) {
        m_current = m_candidates.at(m_index).url;
        rank(m_candidates);
        remember(choicePath(m_id, m_media.language), m_staged);
        emit resultsChanged();
    }
    setState(m_index < 0 ? tr("Loaded from the subtitle cache.") : tr("Online subtitle loaded."));
}
