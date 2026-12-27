#include "Preferences.h"
#include "playback/OnlineSubtitles.h"
#include "playback/TrackPolicy.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSignalSpy>
#include <QStandardPaths>
#include <cstring>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

using namespace SubtitleMatch;
using namespace Qt::StringLiterals;

namespace {
class Reply : public QNetworkReply {
public:
    Reply(const QNetworkRequest &request, QByteArray data, QObject *parent)
        : QNetworkReply(parent), m_data(std::move(data))
    {
        setRequest(request);
        setUrl(request.url());
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, 200);
        open(QIODevice::ReadOnly);
        QTimer::singleShot(10, this, [this] {
            if (isFinished())
                return;
            setFinished(true);
            emit readyRead();
            emit finished();
        });
    }
    void abort() override {
        setError(QNetworkReply::OperationCanceledError, "cancelled");
        setFinished(true);
        emit finished();
    }
    qint64 bytesAvailable() const override { return m_data.size() + QNetworkReply::bytesAvailable(); }
    qint64 readData(char *data, qint64 size) override {
        if (m_data.isEmpty())
            return -1;
        const auto n = std::min<qint64>(size, m_data.size());
        std::memcpy(data, m_data.constData(), n);
        m_data.remove(0, n);
        return n;
    }
private:
    QByteArray m_data;
};

const QByteArray searchResult = "{\"code\":0,\"data\":["
    "    {\"name\":\"Other.S01E02.srt\",\"duration\":9000,\"ext\":\"srt\",\"languages\":[\"简体\"],\"url\":\"https://subtitle.v.geilijiasu.com/bad.srt\"},"
    "    {\"name\":\"North.S01E01.chs.srt\",\"duration\":9000,\"ext\":\"srt\",\"languages\":[\"简体&英语\"],\"url\":\"https://subtitle.v.geilijiasu.com/north.srt\"},"
    "    {\"name\":\"North.S01E01.chs.srt\",\"duration\":90000,\"ext\":\"srt\",\"languages\":[\"简体\"],\"url\":\"https://subtitle.v.geilijiasu.com/long.srt\"},"
    "    {\"name\":\"North.S01E01.chs.srt\",\"duration\":9000,\"ext\":\"srt\",\"languages\":[\"简体\"],\"url\":\"https://127.0.0.1/local.srt\"}"
    "]}";
const QByteArray shooterResult = "[{\"Desc\":\"\",\"Delay\":100,\"Files\":["
    "    {\"Ext\":\"ass\",\"Link\":\"https://www.shooter.cn/api/subapi.php?fetch=abc&nonce=%FE\"},"
    "    {\"Ext\":\"zip\",\"Link\":\"https://www.shooter.cn/api/subapi.php?fetch=bad\"}"
    "]}]";

class Service : public QNetworkAccessManager {
public:
    QList<QByteArray> calls;
    bool titleOnly = false;
    bool wrongLanguage = false;
    QNetworkReply *createRequest(Operation, const QNetworkRequest &request, QIODevice *body) override
    {
        const auto url = request.url().toEncoded();
        calls << url + (body ? body->readAll() : QByteArray{});
        QByteArray data;
        if (url.contains("fetch="))
            data = "1\n00:00:00,100 --> 00:00:08,800\n这里是这样的，听见了吗？\n";
        else if (body)
            data = titleOnly ? QByteArray(1, char(0xff)) : shooterResult;
        else if (url.endsWith("north.srt"))
            data = wrongLanguage ? "1\n00:00:00,100 --> 00:00:08,800\nThis is the first time we are here.\n"
                                 : "1\n00:00:00,100 --> 00:00:08,800\n这是简体字幕，欢迎回来。\n";
        else if (url.contains("name=") || !titleOnly)
            data = searchResult;
        else
            data = "{\"code\":0,\"data\":[]}";
        return new Reply(request, data, this);
    }
};
}

class OnlineTest : public QObject {
    Q_OBJECT
    QTemporaryDir root;
    Media media;
private slots:
    void initTestCase()
    {
        QVERIFY(root.isValid());
        QSettings::setPath(Preferences::storageFormat, QSettings::UserScope, root.path());
        QSettings::setPath(Preferences::storageFormat, QSettings::SystemScope, root.path());
        qputenv("XDG_CACHE_HOME", QFile::encodeName(root.path()));
        media = {root.filePath("North.S01E01.1080p.mkv"), u"zh-Hans"_s, 10, 23.976};
        QByteArray bytes(100003, 0);
        for (int i = 0; i < bytes.size(); ++i)
            bytes[i] = char(i % 251);
        QFile file(media.path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(bytes), bytes.size());
    }
    void init()
    {
        Preferences().setValue("playback/onlineSubtitles", false);
        const auto path = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/subtitles";
        if (path.startsWith(root.path()) && QDir(path).exists())
            QVERIFY(QDir(path).removeRecursively());
    }
    void sampleAndQuery()
    {
        const auto id = fingerprint(media.path);
        QCOMPARE(id.cid, "FF379D6EC05B5E0F63EBF9E7019AC9C8653226B1");
        QCOMPARE(id.shooter, "c67faf40372a3d42b00e265e0f6b36a9;37192738edf9089dd65a876591a3c778;"
                             "398948934e4f6c9d6fcd2a319877b1c7;9579f7e9b2e4fbeaf177bea8692c5d26");
        QCOMPARE(query("North.S01E01.1080p"), "North S01E01");
        QCOMPARE(query("[Group] The.Show.S01E01-02.2160p.WEB-DL.DV"), "The Show S01E01-E02");
        QCOMPARE(query("A.Movie.2024.IMAX.2160p.HEVC-GRP"), "A Movie 2024");
        QCOMPARE(query("New.Show.2x07.WEB-DL"), "New Show S02E07");
        QCOMPARE(TrackPolicy::languageCodes("简体&英语"), QStringList({"zh-Hans", "en"}));
        QCOMPARE(TrackPolicy::languageCodes("繁体"), QStringList({"zh-Hant"}));
        QVERIFY(!safeUrl(QUrl("http://subtitle.v.geilijiasu.com/a")));
        QVERIFY(!safeUrl(QUrl("https://subtitle.v.geilijiasu.com.evil.test/a")));
        QVERIFY(!safeUrl(QUrl("https://a@www.shooter.cn/api/subapi.php")));
    }
    void constraints()
    {
        QList<Candidate> rows;
        QVERIFY(parse(Source::Title, searchResult, media, rows));
        QCOMPARE(rows.size(), 1);
        QVERIFY(!rows[0].automatic);
        QVERIFY(parse(Source::Thunder, searchResult, media, rows));
        QVERIFY(parse(Source::Shooter, shooterResult, media, rows));
        rank(rows);
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows[0].source, Source::Thunder);
        QCOMPARE(rows[1].delayMs, 100);
        QVERIFY(rows[0].automatic);
        rows.clear();
        auto modified = searchResult;
        modified.replace("North.S01E01.chs", "North.S01E01.25fps.chs");
        QVERIFY(parse(Source::Thunder, modified, media, rows));
        QCOMPARE(rows.size(), 1);
        QVERIFY(!rows.front().automatic);
        rows.clear();
        modified = searchResult;
        modified.replace("North.S01E01", "North.S01E01-E02");
        QVERIFY(parse(Source::Thunder, modified, media, rows));
        QVERIFY(rows.isEmpty());
    }
    void automaticThenCached()
    {
        Service service;
        service.wrongLanguage = true;
        OnlineSubtitles online(&service);
        online.setMedia(media, true);
        QCOMPARE(service.calls.size(), 0);
        online.setAutomatic(true);
        QSignalSpy load(&online, &OnlineSubtitles::loadRequested);
        QTRY_COMPARE(load.size(), 1);
        QCOMPARE(service.calls.size(), 4); // first download is mislabeled, try the next
        for (const auto &call : std::as_const(service.calls)) {
            QVERIFY(!call.contains("name="));
            QVERIFY(!call.contains("North"));
            QVERIFY(!call.contains(root.path().toUtf8()));
        }
        QFile file(load[0][0].toString());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readAll().contains("00:00:00,200 --> 00:00:08,900"));
        QCOMPARE(load[0][1].toString(), "zh-Hans");
        online.loaded(load[0][2].toULongLong(), true);
        QVERIFY(!online.busy());
        online.setMedia(media, true);
        QTRY_COMPARE(load.size(), 2);
        QCOMPARE(load[1][0], load[0][0]);
        QCOMPARE(service.calls.size(), 4);
    }
    void manualTitleAndCancellation()
    {
        Service service;
        service.titleOnly = true;
        OnlineSubtitles online(&service);
        online.setMedia(media, false);
        online.setAutomatic(true);
        QVERIFY(!online.busy());
        online.search("smb://example/secret");
        QVERIFY(service.calls.isEmpty());
        online.search("North S01E01");
        QSignalSpy load(&online, &OnlineSubtitles::loadRequested);
        QTRY_VERIFY(!online.busy());
        QCOMPARE(online.results().size(), 1);
        QCOMPARE(load.size(), 0);
        QVERIFY(service.calls.first().endsWith("name=North%20S01E01"));
        online.choose(0);
        online.selectionChanged();
        QTest::qWait(50);
        QCOMPARE(load.size(), 0);
        online.choose(0);
        QTRY_COMPARE(load.size(), 1);
        const auto ticket = load[0][2].toULongLong();
        online.setMedia({}, false);
        QVERIFY(!online.active(ticket));
        online.loaded(ticket, true);
        QVERIFY(!online.available());
        QVERIFY(!online.busy());
        QVERIFY(online.results().isEmpty());
        online.setMedia(media, true);
        online.cancel();
        QTest::qWait(50);
        QCOMPARE(load.size(), 1);
    }
};
QTEST_GUILESS_MAIN(OnlineTest)
#include "OnlineSubtitles.moc"
