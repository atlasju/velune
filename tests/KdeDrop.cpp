#ifdef VELUNE_VULKAN
#include "renderer/VulkanVideoItem.h"
#endif
#include "InputMonitor.h"
#include "LanguageManager.h"
#include "Preferences.h"
#include "SeekPreview.h"
#include "playback/MediaSource.h"
#include "playback/VideoItem.h"

#include <QDBusConnection>
#include <QDBusContext>
#include <QDBusError>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QGuiApplication>
#include <QMimeData>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <qqml.h>

#include <chrono>
#include <clocale>
#include <future>

namespace {
const char kdeMimeType[] = "application/x-kde4-urilist";
const char remoteUrl[] = "smb://viewer@[::1]:1/share/%E7%9B%AE%E5%BD%95%20+%5Bparent%5D%23%2520"
                         "/%E7%94%B5%E5%BD%B1%20+%5Bcut%5D%23%2520.mkv";
const char remoteDirectory[] = "smb://viewer@[::1]:1/share/%E7%9B%AE%E5%BD%95%20%2B%5Bparent%5D%23%2520";
const char playlistUrl[] = "smb://[::1]:1/share/%E7%9B%AE%E5%BD%95%20%2B%5Bparent%5D%23%2520"
                           "/%E7%94%B5%E5%BD%B1%20%2B%5Bcut%5D%23%2520.mkv";

bool hasSubtitle(const VideoItem &video, const QString &path)
{
  for (const auto &entry : video.settings().value(QStringLiteral("tracks")).toList()) {
    const auto track = entry.toMap();
    if (track.value(QStringLiteral("type")).toString() == QStringLiteral("sub")
        && track.value(QStringLiteral("external-filename")).toString() == path) {
      return true;
    }
  }
  return false;
}
}

class KioFuseMock : public QObject, protected QDBusContext
{
  Q_OBJECT
  Q_CLASSINFO("D-Bus Interface", "org.kde.KIOFuse.VFS")

public:
  QString directory;
  QStringList requests;
  bool unavailable = false;

public slots:
  QString mountUrl(const QString &url)
  {
    requests.append(url);
    if (unavailable) {
      sendErrorReply(QDBusError::ServiceUnknown, QStringLiteral("KIOFuse is unavailable for this test"));
      return {};
    }
    return directory;
  }
};

class KdeDrop : public QObject
{
  Q_OBJECT

public:
  explicit KdeDrop(const QString &ffmpeg) : ffmpeg_(ffmpeg) {}

private slots:
  void initTestCase();
  void playsDroppedSmbMedia_data();
  void playsDroppedSmbMedia();
  void fallsBackWhenKioFuseIsUnavailable();

private:
  const QString ffmpeg_;
  QTemporaryDir files_;
  QString mountedClip_;
  QString subtitle_;
  QString localClip_;
  KioFuseMock kioFuse_;
  QDBusConnection bus_ = QDBusConnection::connectToBus(QDBusConnection::SessionBus,
    QStringLiteral("velune-test-kio-fuse"));
};

void KdeDrop::initTestCase()
{
  QVERIFY(files_.isValid());
  kioFuse_.directory = files_.path();
  const QString stem = QStringLiteral("电影 +[cut]#%20");
  mountedClip_ = files_.filePath(stem + QStringLiteral(".mkv"));
  subtitle_ = files_.filePath(stem + QStringLiteral(".srt"));
  localClip_ = files_.filePath(QStringLiteral("local clip.mkv"));
  QProcess generator;
  generator.start(ffmpeg_, {"-v", "error", "-f", "lavfi", "-i", "color=c=red:s=160x90:r=24:d=10",
    "-an", "-c:v", "ffv1", mountedClip_});
  QVERIFY2(generator.waitForFinished(10000), qPrintable(generator.errorString()));
  QVERIFY2(generator.exitStatus() == QProcess::NormalExit && generator.exitCode() == 0,
    generator.readAllStandardError().constData());
  QVERIFY(QFile::copy(mountedClip_, localClip_));
  QFile subtitleFile(subtitle_);
  QVERIFY(subtitleFile.open(QIODevice::WriteOnly));
  const QByteArray cue = "1\n00:00:00,000 --> 00:00:09,000\nKIOFuse subtitle\n";
  QCOMPARE(subtitleFile.write(cue), cue.size());

  QVERIFY2(bus_.isConnected(), qPrintable(bus_.lastError().message()));
  QVERIFY(bus_.registerObject(QStringLiteral("/org/kde/KIOFuse"), &kioFuse_, QDBusConnection::ExportAllSlots));
  QVERIFY2(bus_.registerService(QStringLiteral("org.kde.KIOFuse")), qPrintable(bus_.lastError().message()));
  qmlRegisterType<VideoItem>("Velune.Playback", 1, 0, "VideoItem");
  qmlRegisterType<InputMonitor>("Velune.Playback", 1, 0, "InputMonitor");
  qmlRegisterType<SeekPreview>("Velune.Playback", 1, 0, "SeekPreview");
}

void KdeDrop::playsDroppedSmbMedia_data()
{
  QTest::addColumn<bool>("standardMime");
  QTest::addColumn<bool>("kdeMime");
  QTest::newRow("standard URL") << true << false;
  QTest::newRow("KDE URL only") << false << true;
  QTest::newRow("standard local URL with KDE SMB fallback and playlist append") << true << true;
}

void KdeDrop::playsDroppedSmbMedia()
{
  QFETCH(bool, standardMime);
  QFETCH(bool, kdeMime);
  const bool append = standardMime && kdeMime;
  kioFuse_.requests.clear();

  LanguageManager language;
  QQmlApplicationEngine engine;
  language.exposeTo(engine);
  engine.rootContext()->setContextProperty(QStringLiteral("initialUrl"),
    append ? QUrl::fromLocalFile(localClip_) : QUrl{});
  engine.load(QUrl(QStringLiteral("qrc:/Main.qml")));
  QCOMPARE(engine.rootObjects().size(), 1);
  auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().front());
  QVERIFY(window);
  auto *video = window->findChild<VideoItem *>(QStringLiteral("video"));
  QVERIFY(video);
  QTRY_VERIFY_WITH_TIMEOUT(window->isExposed(), 5000);
  if (append) {
    QTRY_VERIFY2_WITH_TIMEOUT(video->loaded(), qPrintable(video->errorMessage()), 5000);
    QVERIFY(window->setProperty("playlistOpen", true));
  }

  QMimeData mimeData;
  if (standardMime) {
    mimeData.setUrls({kdeMime ? QUrl::fromLocalFile(mountedClip_) : QUrl::fromEncoded(remoteUrl)});
  }
  if (kdeMime) {
    mimeData.setData(kdeMimeType, QByteArray(remoteUrl) + "\r\n");
  }
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
  const QPointF position(window->width() / 4, window->height() / 2);
#else
  const QPoint position(window->width() / 4, window->height() / 2);
#endif
  const auto action = standardMime ? Qt::CopyAction : Qt::LinkAction;
  const Qt::DropActions actions = standardMime ? action | Qt::MoveAction : action;
  QDragEnterEvent enter(position, actions, &mimeData, Qt::LeftButton, Qt::NoModifier);
  QCoreApplication::sendEvent(window, &enter);
  QVERIFY(enter.isAccepted());
  QCOMPARE(enter.dropAction(), action);
  QDropEvent drop(position, actions, &mimeData, Qt::LeftButton, Qt::NoModifier);
  QCoreApplication::sendEvent(window, &drop);
  QVERIFY(drop.isAccepted());
  QCOMPARE(drop.dropAction(), action);

  QTRY_COMPARE_WITH_TIMEOUT(video->playlist().size(), append ? 2 : 1, 5000);
  if (append) {
    QCOMPARE(video->playlistIndex(), 0);
    QCOMPARE(video->playlist().first().toMap().value(QStringLiteral("path")).toString(), localClip_);
    video->playIndex(1);
  }
  QTRY_VERIFY2_WITH_TIMEOUT(video->loaded() && video->playlistIndex() == (append ? 1 : 0),
    qPrintable(video->errorMessage()), 5000);
  QTRY_VERIFY_WITH_TIMEOUT(hasSubtitle(*video, subtitle_), 5000);
  const auto entry = video->playlist().last().toMap();
  QCOMPARE(entry.value(QStringLiteral("path")).toString(), append ? mountedClip_ : QString::fromLatin1(playlistUrl));
  QCOMPARE(entry.value(QStringLiteral("previewPath")).toString(), mountedClip_);
  const QStringList expectedRequests = append ? QStringList{} : QStringList{QString::fromLatin1(remoteDirectory)};
  QCOMPARE(kioFuse_.requests, expectedRequests);
  SeekPreview preview;
  preview.setWidth(176);
  preview.request(entry.value(QStringLiteral("previewPath")).toString(), 1);
  QTRY_VERIFY_WITH_TIMEOUT(preview.implicitHeight() > 0, 6000);
}

void KdeDrop::fallsBackWhenKioFuseIsUnavailable()
{
  kioFuse_.requests.clear();
  kioFuse_.unavailable = true;
  const QUrl url = QUrl::fromEncoded(remoteUrl);
  auto resolved = std::async(std::launch::async, [url] { return MediaSource::resolve(url); });
  QTRY_VERIFY_WITH_TIMEOUT(resolved.wait_for(std::chrono::seconds(0)) == std::future_status::ready, 6000);
  QCOMPARE(resolved.get(), url);
  QCOMPARE(kioFuse_.requests, QStringList{QString::fromLatin1(remoteDirectory)});
}

int main(int argc, char *argv[])
{
  if (qEnvironmentVariable("VELUNE_TEST_PRIVATE_BUS") != QStringLiteral("1")
      || qEnvironmentVariableIsEmpty("DBUS_SESSION_BUS_ADDRESS")) {
    qInfo("Skipping KDE drop test because it requires a private D-Bus session.");
    return 77;
  }
  if (qEnvironmentVariableIsEmpty("DISPLAY") && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY")
      && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
    qInfo("Skipping KDE drop test because no graphical display is available.");
    return 77;
  }
  const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
  if (ffmpeg.isEmpty()) {
    qInfo("Skipping KDE drop test because ffmpeg is unavailable.");
    return 77;
  }
  QTemporaryDir config;
  if (!config.isValid()) {
    qCritical("Could not create isolated application settings for the KDE drop test.");
    return 1;
  }
  QSettings::setPath(Preferences::storageFormat, QSettings::UserScope, config.path());
  QSettings::setPath(Preferences::storageFormat, QSettings::SystemScope, config.path());
  qputenv("XDG_CONFIG_HOME", QFile::encodeName(config.path()));
  qputenv("XDG_CONFIG_DIRS", QFile::encodeName(config.path()));
  qputenv("XDG_CURRENT_DESKTOP", "KDE");
  qputenv("GIO_USE_VFS", "local");
  QGuiApplication app(argc, argv);
  std::setlocale(LC_NUMERIC, "C");
#ifdef VELUNE_VULKAN
  VulkanSetup graphics;
  if (qEnvironmentVariableIsSet("VELUNE_TEST_VULKAN")) {
    if (!graphics.enable()) {
      qCritical("Vulkan is unavailable on this display.");
      return 1;
    }
  } else
#endif
  {
#ifdef Q_OS_LINUX
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
#else
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
#endif
  }
  KdeDrop test(ffmpeg);
  return QTest::qExec(&test, argc, argv);
}

#include "KdeDrop.moc"
