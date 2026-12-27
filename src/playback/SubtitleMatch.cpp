#include "SubtitleMatch.h"
#include "TrackPolicy.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;
namespace SubtitleMatch {

Fingerprint fingerprint(const QString &path)
{
    // Four seeks, 64 KiB in total on a normal video, shared across both protocols.
    // The legacy digests are provider identifiers, never used as integrity checks.
    QFile file(path);
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly | QIODevice::Unbuffered))
        return {};
    const qint64 size = file.size();
    if (size < 12288)
        return {};
    constexpr int block = 20480;
    const auto read = [&](qint64 offset, int length) {
        return file.seek(offset) ? file.read(length) : QByteArray{};
    };
    const bool small = size < 3 * block;
    const auto head = read(0, small ? int(size) : block);
    const auto third = small ? head.mid(size / 3, 4096) : read(size / 3, block);
    const auto twoThirds = small ? head.mid(size / 3 * 2, 4096) : read(size / 3 * 2, 4096);
    const auto tail = small ? head : read(size - block, block);
    if (head.size() != (small ? size : block) || third.size() != (small ? 4096 : block)
        || twoThirds.size() != 4096 || tail.size() != head.size() || file.size() != size)
        return {};
    const auto digest = [](const QByteArray &data) {
        return QCryptographicHash::hash(data, QCryptographicHash::Md5).toHex();
    };
    const QByteArray shooter = digest(head.mid(4096, 4096)) + ';' + digest(twoThirds) + ';'
        + digest(third.left(4096)) + ';' + digest(tail.mid(tail.size() - 8192, 4096));
    const QByteArray sample = small ? head : head + third + tail;
    return {QCryptographicHash::hash(sample, QCryptographicHash::Sha1).toHex().toUpper(), shooter,
            QCryptographicHash::hash(QByteArray::number(size) + ':' + sample + twoThirds,
                                     QCryptographicHash::Sha256).toHex()};
}

namespace {
const QRegularExpression episode(
    uR"((?i)(?<![a-z0-9])(?:s(\d{1,3})[ ._-]*e|(\d{1,2})x)(\d{1,4})(?:[ ._]*(?:-[ ._]*e?|e)(\d{1,3})(?![a-z0-9]))?(?!\d))"_s);
const QRegularExpression year(uR"((?<!\d)((?:19|20)\d\d)(?!\d))"_s);
const QRegularExpression release(
    uR"((?i)(?<![a-z0-9])(?:\d{3,4}[pi]|[248]k|web[ ._-]?(?:dl|rip)|b[dr]rip|blu[ ._-]?ray|remux|hdtv|dvdrip|[hx]\.?26[45]|hevc|av1|hdr|dv|imax|extended|theatrical|director'?s[ ._-]*cut)(?![a-z0-9]))"_s);

struct Edition {
    QString title;
    QString episodeId;
    QString date;
    QString cut;
    QString medium;
    QString releaseGroup;
};

Edition edition(const QString &name)
{
    Edition e;
    auto match = episode.match(name);
    if (match.hasMatch()) {
        const int season = match.captured(1).toInt() + match.captured(2).toInt();
        e.episodeId = u"S%1E%2"_s.arg(season, 2, 10, u'0').arg(match.captured(3).toInt(), 2, 10, u'0');
        if (match.captured(4).toInt() > match.captured(3).toInt())
            e.episodeId += u"-E%1"_s.arg(match.captured(4).toInt(), 2, 10, u'0');
    }
    static const QRegularExpression chineseEpisode(uR"((?:第(\d+)季\s*)?第(\d+)[集话話])"_s);
    if (const auto cn = chineseEpisode.match(name); e.episodeId.isEmpty() && cn.hasMatch()) {
        e.episodeId = u"S%1E%2"_s.arg(std::max(1, cn.captured(1).toInt()), 2, 10, u'0')
                                      .arg(cn.captured(2).toInt(), 2, 10, u'0');
    }
    const auto date = year.match(name, 1);
    e.date = date.captured(1);
    qsizetype end = name.size();
    for (const auto &tag : {match, date, release.match(name)}) {
        if (tag.capturedStart() > 0)
            end = std::min(end, tag.capturedStart());
    }
    static const QRegularExpression separators(uR"([._\[\]\(\)]+)"_s);
    e.title = name.left(end).replace(separators, u" "_s).simplified();
    static const QRegularExpression cut(uR"((?i)\b(extended|theatrical|director'?s[ ._-]*cut|unrated|redux)\b|加长版|导演剪辑版|剧场版)"_s);
    e.cut = cut.match(name).captured().toLower();
    static const QRegularExpression medium(uR"((?i)\b(web[ ._-]?(?:dl|rip)|blu[ ._-]?ray|bdrip|hdtv|dvdrip)\b)"_s);
    e.medium = medium.match(name).captured().left(2).toLower();
    static const QRegularExpression group(uR"((?i)-([a-z0-9]{2,24})(?:\.(?:chs|cht|eng|zh|en|srt|ass|ssa|vtt))*$)"_s);
    e.releaseGroup = group.match(name).captured(1).toLower();
    return e;
}

bool score(Candidate &c, const Media &media, const Edition &movie)
{
    if (!safeUrl(c.url) || !QStringList{u"srt"_s, u"ass"_s, u"ssa"_s, u"vtt"_s}.contains(c.format)
        || c.delayMs < -600000 || c.delayMs > 600000)
        return false;
    const auto sub = edition(c.title);
    const bool hash = c.source != Source::Title;
    const bool series = !movie.episodeId.isEmpty();
    if ((series && !sub.episodeId.isEmpty() && movie.episodeId != sub.episodeId)
        || (!series && !movie.date.isEmpty() && !sub.date.isEmpty() && movie.date != sub.date)
        || (!movie.cut.isEmpty() && !sub.cut.isEmpty() && movie.cut != sub.cut)
        || (media.duration > 0 && c.end > media.duration + 10))
        return false;
    static const QRegularExpression frameRate(uR"((?i)\b(23\.976|23\.98|24|25|29\.97|30)\s*fps\b)"_s);
    static const QRegularExpression partial(uR"((?i)\b(?:forced|commentary|signs|songs)\b|仅强制|仅特效|仅对白之外)"_s);
    const double fps = frameRate.match(c.title).captured(1).toDouble();
    const bool badRate = fps && media.fps && std::abs(fps - media.fps) > 0.08;
    const bool sameRelease = !movie.releaseGroup.isEmpty() && movie.releaseGroup == sub.releaseGroup;
    const bool wanted = media.language.isEmpty() || c.languages.contains(media.language)
        || (media.language.startsWith(u"zh") && c.languages.contains(u"zh"_s));
    c.automatic = hash && (wanted || c.languages.isEmpty()) && !badRate
        && !partial.match(c.title).hasMatch() && (sub.cut.isEmpty() || sub.cut == movie.cut)
        && (series || sub.episodeId.isEmpty());
    const bool sameTitle = !movie.title.isEmpty() && sub.title.contains(movie.title, Qt::CaseInsensitive);
    c.rank = (hash && c.automatic ? 500 : hash ? 60 : 0) + (wanted ? 140 : c.languages.isEmpty() ? 40 : 0)
        + (sameTitle ? 65 : 0)
        + (sameRelease ? 40 : 0)
        + (series && sub.episodeId == movie.episodeId ? 65 : 0)
        + (!movie.date.isEmpty() && movie.date == sub.date ? 25 : 0)
        + (!movie.medium.isEmpty() && movie.medium == sub.medium ? 25 : 0)
        + (!movie.cut.isEmpty() && movie.cut == sub.cut ? 35 : 0) - (badRate ? 100 : 0);
    if (media.duration > 0 && c.end > 0)
        c.rank += int(std::clamp(50.0 - 200 * std::abs(1.0 - c.end / media.duration), -100.0, 50.0));
    return true;
}
}

QString query(const QString &stem)
{
    QString text = stem.normalized(QString::NormalizationForm_KC);
    static const QRegularExpression prefix(uR"(^\s*\[[^\]]{1,48}\]\s*)"_s);
    text.remove(prefix);
    const auto id = edition(text);
    QString title = id.title;
    if (!id.episodeId.isEmpty() && episode.match(text).capturedStart() > 0)
        title += u' ' + id.episodeId;
    else if (!id.date.isEmpty())
        title += u' ' + id.date;
    return title.simplified().left(160);
}

bool safeUrl(const QUrl &url)
{
    if (!url.isValid() || url.scheme() != u"https" || url.port(443) != 443
        || !url.userInfo().isEmpty() || url.hasFragment())
        return false;
    return (url.host() == u"www.shooter.cn" && url.path() == u"/api/subapi.php")
        || url.host() == u"subtitle.v.geilijiasu.com";
}

bool parse(Source source, const QByteArray &response, const Media &media, QList<Candidate> &matches)
{
    const bool shooter = source == Source::Shooter;
    if (shooter && response == QByteArray(1, char(0xff)))
        return true;
    const auto json = QJsonDocument::fromJson(response);
    if (shooter ? !json.isArray() : json.object()["code"].toInt(-1) != 0 || !json.object()["data"].isArray())
        return false;
    const auto items = shooter ? json.array() : json.object()["data"].toArray();
    const auto movie = edition(QFileInfo(media.path).completeBaseName());
    int examined = 0;
    for (const auto &entry : items) {
        const auto obj = entry.toObject();
        const auto files = shooter ? obj["Files"].toArray() : QJsonArray{entry};
        for (const auto &file : files) {
            if (++examined > 150)
                return true;
            Candidate c{source};
            c.url = QUrl(file.toObject()[shooter ? "Link" : "url"].toString(), QUrl::StrictMode);
            c.format = file.toObject()[shooter ? "Ext" : "ext"].toString().toLower();
            c.title = obj[shooter ? "Desc" : "name"].toString().left(240).simplified();
            if (shooter) {
                c.delayMs = obj["Delay"].toInt();
            } else {
                c.end = obj["duration"].toDouble() / 1000;
                if (c.end < 0 || c.end > 366 * 86400)
                    continue;
                c.languages = TrackPolicy::languageCodes(obj["languages"].toVariant().toStringList().join(u'&'));
            }
            if (score(c, media, movie))
                matches.append(c);
        }
    }
    return true;
}

void rank(QList<Candidate> &matches)
{
    std::stable_sort(matches.begin(), matches.end(), [](const Candidate &a, const Candidate &b) {
        return a.rank > b.rank;
    });
    QSet<QUrl> seen;
    matches.removeIf([&](const Candidate &match) {
        if (seen.contains(match.url) || seen.size() >= 12)
            return true;
        seen.insert(match.url);
        return false;
    });
}

}
