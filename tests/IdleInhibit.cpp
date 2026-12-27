#include "Preferences.h"
#include "platform/linux/PlaybackInhibitor.h"
#include "playback/VideoItem.h"

#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusServiceWatcher>
#include <QDBusVirtualObject>
#include <QGuiApplication>
#include <QHash>
#include <QProcess>
#include <QQuickWindow>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include <clocale>
#include <memory>
#include <optional>

namespace {

using Velune::Desktop::PlaybackInhibitor;

const auto screenSaver = QStringLiteral("org.freedesktop.ScreenSaver");
const auto screenSaverPath = QStringLiteral("/org/freedesktop/ScreenSaver");
const auto sessionManager = QStringLiteral("org.gnome.SessionManager");
const auto sessionManagerPath = QStringLiteral("/org/gnome/SessionManager");
const auto appId = QStringLiteral("velune");
const auto reason = QStringLiteral("Playing a video");

class IdleService : public QDBusVirtualObject
{
public:
    IdleService(const QString &service, const QString &path)
        : service_(service)
        , releaseMethod_(service == sessionManager ? QStringLiteral("Uninhibit") : QStringLiteral("UnInhibit"))
        , bus_(QDBusConnection::connectToBus(QDBusConnection::SessionBus, QUuid::createUuid().toString()))
    {
        senders_.setConnection(bus_);
        senders_.setWatchMode(QDBusServiceWatcher::WatchForUnregistration);
        connect(&senders_, &QDBusServiceWatcher::serviceUnregistered, this, [this](const QString &sender) {
            cookies_.remove(sender);
            senders_.removeWatchedService(sender);
        });
        ready = bus_.registerVirtualObject(path, this) && bus_.registerService(service);
    }

    ~IdleService() override
    {
        QDBusConnection::disconnectFromBus(bus_.name());
    }

    bool unregisterService() { return bus_.unregisterService(service_); }
    qsizetype active() const { return cookies_.size(); }

    QString introspect(const QString &) const override { return {}; }

    bool handleMessage(const QDBusMessage &message, const QDBusConnection &connection) override
    {
        if (message.interface() != service_)
            return false;
        if (message.member() == QStringLiteral("Inhibit")) {
            requests.append(message);
            if (refuse)
                return connection.send(message.createErrorReply(QDBusError::NotSupported, QStringLiteral("Unavailable")));

            const uint cookie = requests.size() - 1;
            cookies_.insert(message.service(), cookie);
            senders_.addWatchedService(message.service());
            if (delayReply) {
                delayedReply_ = message.createReply(QVariant::fromValue(cookie));
                return true;
            }
            return connection.send(message.createReply(QVariant::fromValue(cookie)));
        }
        if (message.member() == releaseMethod_) {
            releases.append(message);
            const auto cookie = cookies_.find(message.service());
            if (cookie != cookies_.end() && message.arguments() == QVariantList{QVariant::fromValue(cookie.value())})
                cookies_.erase(cookie);
            return connection.send(message.createReply());
        }
        return false;
    }

    void sendDelayedReply()
    {
        bus_.send(delayedReply_.value());
        delayedReply_.reset();
    }

    bool ready = false;
    bool refuse = false;
    bool delayReply = false;
    QList<QDBusMessage> requests;
    QList<QDBusMessage> releases;

private:
    QString service_;
    QString releaseMethod_;
    QDBusConnection bus_;
    QDBusServiceWatcher senders_;
    QHash<QString, uint> cookies_;
    std::optional<QDBusMessage> delayedReply_;
};

}

class IdleInhibitTest : public QObject
{
    Q_OBJECT

private slots:
    void screenSaverLifecycle_data();
    void screenSaverLifecycle();
    void fallsBackToSessionIdle();
    void dropsPendingInhibitWhenPaused();
    void recoversWhenScreenSaverRestarts();
    void followsFullscreenPlayback_data();
    void followsFullscreenPlayback();
};

void IdleInhibitTest::screenSaverLifecycle_data()
{
    QTest::addColumn<QString>("service");
    QTest::addColumn<QString>("path");
    QTest::newRow("freedesktop") << screenSaver << screenSaverPath;
    QTest::newRow("short path") << screenSaver << QStringLiteral("/ScreenSaver");
    QTest::newRow("Xfce") << QStringLiteral("org.xfce.ScreenSaver") << QStringLiteral("/org/xfce/ScreenSaver");
    QTest::newRow("MATE") << QStringLiteral("org.mate.ScreenSaver") << QStringLiteral("/org/mate/ScreenSaver");
}

void IdleInhibitTest::screenSaverLifecycle()
{
    QFETCH(QString, service);
    QFETCH(QString, path);
    IdleService desktop(service, path);
    QVERIFY(desktop.ready);

    {
        PlaybackInhibitor inhibitor;
        inhibitor.setActive(false);
        inhibitor.setActive(true);
        inhibitor.setActive(true);
        QTRY_COMPARE(desktop.requests.size(), 1);
        QCOMPARE(desktop.requests.front().arguments(), (QVariantList{appId, reason}));
        QCOMPARE(desktop.active(), 1);

        // Wait for the cookie to reach the client before verifying explicit release.
        QTest::qWait(25);
        inhibitor.setActive(false);
        inhibitor.setActive(false);
        QTRY_COMPARE(desktop.releases.size(), 1);
        QCOMPARE(desktop.releases.front().arguments(), QVariantList{0u});
        QCOMPARE(desktop.releases.front().service(), desktop.requests.front().service());
        QCOMPARE(desktop.active(), 0);

        inhibitor.setActive(true);
        QTRY_COMPARE(desktop.requests.size(), 2);
        QTest::qWait(25);
    }

    QTRY_COMPARE(desktop.releases.size(), 2);
    QCOMPARE(desktop.releases.back().arguments(), QVariantList{1u});
    QCOMPARE(desktop.active(), 0);
}

void IdleInhibitTest::fallsBackToSessionIdle()
{
    IdleService desktop(screenSaver, screenSaverPath);
    IdleService session(sessionManager, sessionManagerPath);
    QVERIFY(desktop.ready);
    QVERIFY(session.ready);
    desktop.refuse = true;

    PlaybackInhibitor inhibitor;
    inhibitor.setActive(true);
    QTRY_COMPARE(session.requests.size(), 1);
    QCOMPARE(desktop.requests.size(), 1);
    QCOMPARE(session.requests.front().signature(), QStringLiteral("susu"));
    QCOMPARE(session.requests.front().arguments(), (QVariantList{appId, 0u, reason, 8u}));
    QTest::qWait(25);
    inhibitor.setActive(false);
    QTRY_COMPARE(session.releases.size(), 1);
    QCOMPARE(session.releases.front().arguments(), QVariantList{0u});
    QCOMPARE(session.active(), 0);
}

void IdleInhibitTest::dropsPendingInhibitWhenPaused()
{
    IdleService desktop(screenSaver, screenSaverPath);
    QVERIFY(desktop.ready);
    desktop.delayReply = true;

    PlaybackInhibitor inhibitor;
    inhibitor.setActive(true);
    QTRY_COMPARE(desktop.active(), 1);
    inhibitor.setActive(false);
    QTRY_COMPARE(desktop.active(), 0);
    QVERIFY(desktop.releases.isEmpty());
    desktop.sendDelayedReply();

    desktop.delayReply = false;
    inhibitor.setActive(true);
    QTRY_COMPARE(desktop.requests.size(), 2);
    QCOMPARE(desktop.active(), 1);
    QVERIFY(desktop.requests.front().service() != desktop.requests.back().service());
    inhibitor.setActive(false);
    QTRY_COMPARE(desktop.active(), 0);
}

void IdleInhibitTest::recoversWhenScreenSaverRestarts()
{
    IdleService original(screenSaver, screenSaverPath);
    QVERIFY(original.ready);
    PlaybackInhibitor inhibitor;
    inhibitor.setActive(true);
    QTRY_COMPARE(original.active(), 1);
    QTest::qWait(25);
    QVERIFY(original.unregisterService());

    IdleService replacement(screenSaver, screenSaverPath);
    QVERIFY(replacement.ready);
    QTRY_COMPARE(replacement.active(), 1);
    QTRY_COMPARE(original.releases.size(), 1);
    QCOMPARE(original.active(), 0);
    QCOMPARE(replacement.requests.size(), 1);
    QVERIFY(replacement.releases.isEmpty());
    inhibitor.setActive(false);
    QTRY_COMPARE(replacement.active(), 0);
}

void IdleInhibitTest::followsFullscreenPlayback_data()
{
    QTest::addColumn<QString>("service");
    QTest::addColumn<QString>("path");
    QTest::newRow("screensaver") << screenSaver << screenSaverPath;
    QTest::newRow("session manager") << sessionManager << sessionManagerPath;
}

void IdleInhibitTest::followsFullscreenPlayback()
{
    QFETCH(QString, service);
    QFETCH(QString, path);
    const auto ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
        QSKIP("ffmpeg is required to generate the playback fixture.");
    QTemporaryDir files;
    QVERIFY(files.isValid());
    const auto clip = files.filePath(QStringLiteral("silent-video.mkv"));
    QProcess generator;
    generator.start(ffmpeg, {"-v", "error", "-f", "lavfi", "-i", "color=c=red:s=160x90:r=24:d=20",
        "-an", "-c:v", "ffv1", clip});
    QVERIFY2(generator.waitForFinished(10000), qPrintable(generator.errorString()));
    QVERIFY2(generator.exitStatus() == QProcess::NormalExit && generator.exitCode() == 0,
        generator.readAllStandardError().constData());

    IdleService desktop(service, path);
    QVERIFY(desktop.ready);
    QQuickWindow window;
    auto video = std::make_unique<VideoItem>(window.contentItem());
    window.resize(480, 288);
    window.showFullScreen();
    QTRY_VERIFY(window.isExposed() && window.visibility() == QWindow::FullScreen);
    video->setSize(window.size());
    QTRY_VERIFY(window.isSceneGraphInitialized() && video->idle());
    QCOMPARE(window.rendererInterface()->graphicsApi(), QSGRendererInterface::Software);
    QTest::qWait(100);
    QCOMPARE(desktop.requests.size(), 0);

    video->open(QUrl::fromLocalFile(clip));
    QTRY_VERIFY2_WITH_TIMEOUT(video->loaded() && !video->paused() && video->position() > 0.05,
        qPrintable(video->errorMessage()), 5000);
    QTRY_COMPARE(desktop.active(), 1);
    QCOMPARE(desktop.requests.size(), 1);

    video->togglePause();
    QTRY_VERIFY(video->paused());
    QTRY_COMPARE(desktop.active(), 0);
    QCOMPARE(desktop.requests.size(), 1);

    video->togglePause();
    QTRY_VERIFY(!video->paused());
    QTRY_COMPARE(desktop.active(), 1);
    QCOMPARE(desktop.requests.size(), 2);
    video->stop();
    QTRY_VERIFY(video->idle() && !video->loaded());
    QTRY_COMPARE(desktop.active(), 0);
    QCOMPARE(desktop.requests.size(), 2);

    video->open(QUrl::fromLocalFile(clip));
    QTRY_VERIFY2_WITH_TIMEOUT(video->loaded() && video->position() > 0.05,
        qPrintable(video->errorMessage()), 5000);
    QTRY_COMPARE(desktop.active(), 1);
    QCOMPARE(desktop.requests.size(), 3);
    video.reset();
    QTRY_COMPARE(desktop.active(), 0);
    QCOMPARE(desktop.requests.size(), 3);
}

int main(int argc, char **argv)
{
    if (qEnvironmentVariable("VELUNE_TEST_PRIVATE_BUS") != QStringLiteral("1")
        || qEnvironmentVariableIsEmpty("DBUS_SESSION_BUS_ADDRESS")) {
        qInfo("Skipping idle inhibition test because it requires a private D-Bus session.");
        return 77;
    }

    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    std::setlocale(LC_NUMERIC, "C");

    QTemporaryDir config;
    if (!config.isValid()) {
        qCritical("Could not create a temporary settings directory for the idle inhibition test.");
        return 1;
    }
    QSettings::setPath(Preferences::storageFormat, QSettings::UserScope, config.path());
    QSettings::setPath(Preferences::storageFormat, QSettings::SystemScope, config.path());
    IdleInhibitTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "IdleInhibit.moc"
