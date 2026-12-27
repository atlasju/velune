#include "Preferences.h"
#include "platform/MediaIO.h"
#include "playback/MediaSource.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>
#include <chrono>

using namespace std::chrono_literals;

class PlatformSmoke : public QObject
{
    Q_OBJECT
private slots:
    void fileBackedPreferences()
    {
        QTemporaryDir config;
        QVERIFY(config.isValid());
        QSettings::setPath(Preferences::storageFormat, QSettings::UserScope, config.path());
        QSettings::setPath(Preferences::storageFormat, QSettings::SystemScope, config.path());
        Preferences settings;
        const auto path = settings.fileName();
        QVERIFY(QDir::fromNativeSeparators(path).startsWith(config.path() + '/'));
#ifdef Q_OS_WIN
        QVERIFY(path.endsWith("/Velune/velune.ini"));
#else
        QCOMPARE(path, QSettings("Velune", "velune").fileName());
        QVERIFY(path.endsWith("/Velune/velune.conf"));
#endif
        settings.setValue("playback/audioLanguage", "en");
        settings.sync();
        QCOMPARE(settings.status(), QSettings::NoError);
        QSettings overlay(path, QSettings::IniFormat);
        QCOMPARE(overlay.value("playback/audioLanguage").toString(), "en");
    }

    void unicodePaths()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath(QStringLiteral("电影 +[HDR] #1.mkv"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        QVERIFY(MediaSource::isAbsoluteLocalPath(path));
        QVERIFY(!MediaSource::isAbsoluteLocalPath(QStringLiteral("smb://server/media/name")));
        QCOMPARE(MediaSource::fromInput(path).toLocalFile(), path);
        QCOMPARE(MediaSource::resolve(QUrl::fromLocalFile(path)).toLocalFile(), path);
#ifdef Q_OS_WIN
        QVERIFY(MediaSource::isAbsoluteLocalPath(QStringLiteral("C:/movies/test.mkv")));
        QVERIFY(!MediaSource::isAbsoluteLocalPath(QStringLiteral("C:relative.mkv")));
#endif
    }

    void uncConversion()
    {
        const auto url = MediaSource::fromInput(QStringLiteral("smb://nas/Media/电影/part +[cut]%23%2520.mkv"));
        const auto unc = QStringLiteral("//nas/Media/电影/part +[cut]#%20.mkv");
        QCOMPARE(MediaSource::windowsUncPath(url), unc);
        QCOMPARE(MediaSource::windowsUncPath(QUrl("smb://[2001:db8::1]:445/share/movie.mkv")),
                 QStringLiteral("//2001-db8--1.ipv6-literal.net/share/movie.mkv"));
#ifdef Q_OS_WIN
        QCOMPARE(MediaSource::resolve(url).toLocalFile(), unc);
        QCOMPARE(MediaSource::fromInput(QDir::toNativeSeparators(unc)).toLocalFile(), unc);
#endif
        for (const auto *input : {"smb://nas", "smb://nas/share/../other", "smb://nas:444/share/movie",
                                 "smb://user:secret@nas/share/file", "https://nas/share/file",
                                 "smb://nas/share/a%2Fb", "smb://nas/share/%2E%2E/other",
                                 "smb://nas/share/a%5Cb", "smb://nas/share/file%00.mkv"}) {
            QVERIFY2(MediaSource::windowsUncPath(QUrl(input)).isEmpty(), input);
        }
    }

    void seekablePreview()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile file(dir.filePath(QStringLiteral("预览 +[A].mkv")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("0123456789"), 10);
        file.close();
        auto url = QUrl::fromLocalFile(file.fileName());
        auto token = MediaIO::makeCancellation(MediaIO::Clock::now() + 10s);
        auto stream = MediaIO::openPreview(url, *token);
        QVERIFY(stream);
        QCOMPARE(stream->size(), 10);
        using MediaIO::SeekFrom;
        QCOMPARE(stream->seek(2, SeekFrom::Start), 2);
        QCOMPARE(stream->seek(1, SeekFrom::Current), 3);
        char bytes[8] = {};
        QCOMPARE(stream->read(bytes, 3), 3);
        QCOMPARE(QByteArray(bytes, 3), "345");
        QCOMPARE(stream->seek(-2, SeekFrom::End), 8);
        QCOMPARE(stream->read(bytes, 8), 2);
        QCOMPARE(QByteArray(bytes, 2), "89");
        QCOMPARE(stream->read(bytes, 1), 0);
        token->cancel();
        QVERIFY(token->interrupted());
        QVERIFY(!MediaIO::openPreview(url, *token));
        auto expired = MediaIO::makeCancellation(MediaIO::Clock::now() - 1ms);
        QVERIFY(!MediaIO::openPreview(url, *expired));
    }
};

QTEST_GUILESS_MAIN(PlatformSmoke)
#include "PlatformSmoke.moc"
