#ifdef VELUNE_VULKAN
#include "renderer/VulkanVideoItem.h"
#endif
#include "InputMonitor.h"
#include "SeekPreview.h"
#include "LanguageManager.h"
#include "playback/MediaSource.h"
#include "playback/TrackPolicy.h"
#include "playback/VideoItem.h"

#include <QColor>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QRawFont>
#include <QGuiApplication>
#include <QImage>
#include <QLocale>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include "Preferences.h"
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
#include <qqml.h>

#include <clocale>
#include <cmath>

namespace {

bool colorsMatch(const QColor &actual, const QColor &expected)
{
  if (!actual.isValid()) {
    return false;
  }
  const int difference = std::abs(actual.red() - expected.red())
    + std::abs(actual.green() - expected.green())
    + std::abs(actual.blue() - expected.blue());
  return difference < 100;
}

bool showsFrame(QQuickWindow &window, const QColor &expectedTop)
{
  const QImage frame = window.grabWindow();
  if (frame.isNull()) {
    return false;
  }
  const int x = frame.width() / 2;
  const QColor top = frame.pixelColor(x, frame.height() * 35 / 100);
  const QColor bottom = frame.pixelColor(x, frame.height() * 65 / 100);
  return colorsMatch(top, expectedTop) && colorsMatch(bottom, Qt::blue);
}

QColor frameColorAt(QQuickWindow &window, double x, double y)
{
  const QImage frame = window.grabWindow();
  if (frame.isNull()) {
    return {};
  }
  return frame.pixelColor(static_cast<int>(frame.width() * x),
    static_cast<int>(frame.height() * y));
}

void clickItem(QQuickWindow &window, QQuickItem &item)
{
  const QPoint position = item.mapToScene(QPointF(item.width() / 2, item.height() / 2)).toPoint();
  QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, position);
}

QQuickItem *findVisualItem(QQuickItem &parent, QStringView name)
{
  for (auto *child : parent.childItems()) {
    if (child->objectName() == name) {
      return child;
    }
    if (auto *match = findVisualItem(*child, name)) {
      return match;
    }
  }
  return nullptr;
}

QList<int> externalTracks(const VideoItem &video, const QString &type)
{
  QList<int> ids;
  const auto tracks = video.settings().value(QStringLiteral("tracks")).toList();
  for (const QVariant &entry : tracks) {
    const QVariantMap track = entry.toMap();
    if (track.value(QStringLiteral("external")).toBool()
      && track.value(QStringLiteral("type")).toString() == type) {
      ids.append(track.value(QStringLiteral("id")).toInt());
    }
  }
  return ids;
}

QVariantMap selectedTrack(const VideoItem &video, QStringView type)
{
  const auto tracks = video.settings().value(QStringLiteral("tracks")).toList();
  for (const QVariant &entry : tracks) {
    const auto track = entry.toMap();
    if (track.value(QStringLiteral("selected")).toBool()
      && track.value(QStringLiteral("type")).toString() == type) {
      return track;
    }
  }
  return {};
}

bool writeTestSubtitle(const QString &path, const QByteArray &text)
{
  QFile file(path);
  const QByteArray cue = "1\n00:00:00,000 --> 00:00:07,000\n" + text + '\n';
  return file.open(QIODevice::WriteOnly) && file.write(cue) == cue.size();
}

QStringList playlistPaths(const VideoItem &video)
{
  QStringList paths;
  for (const auto &row : video.playlist()) {
    paths.append(row.toMap().value(QStringLiteral("path")).toString());
  }
  return paths;
}

bool resumeNearEnd(VideoItem &video)
{
  if (!QTest::qWaitFor([&] { return video.duration() > 7.5; }, 5000)) {
    return false;
  }
  if (!video.paused()) {
    video.togglePause();
    if (!QTest::qWaitFor([&] { return video.paused(); }, 5000)) {
      return false;
    }
  }

  const double seekPosition = video.duration() - 0.8;
  video.seek(seekPosition);
  if (!QTest::qWaitFor([&] { return std::abs(video.position() - seekPosition) < 0.15; }, 5000)) {
    return false;
  }

  video.togglePause();
  return true;
}

} // namespace

class PlaybackSmoke : public QObject
{
  Q_OBJECT

public:
  explicit PlaybackSmoke(const QString &ffmpeg) : ffmpeg_(ffmpeg) {}

private slots:
  void initTestCase();
  void resolvesSystemLanguages();
  void persistsLanguage();
  void changesLanguageDuringPlayback();
  void preservesSmbUrls();
  void playsSeeksAndRecovers();
  void changesLayoutAndTracks();
  void playsAndEditsPlaylist();
  void hidesAndRevealsOverlays();
  void previewsLocalAndMountedMedia();
  void hdrAndControls();
  void ranksTrackLanguages();
  void selectsPreferredTracksAcrossPlaylist();
  void persistsPreferredTrackLanguages();
  void onlineSubtitles();
  void subtitleFonts();
  void assStyles();

private:
  QString ffmpeg_;
  QTemporaryDir clips_;
  QString clip_;
};

void PlaybackSmoke::initTestCase()
{
  QVERIFY(clips_.isValid());
  clip_ = clips_.filePath(QStringLiteral("test colors.mkv"));
  QProcess generator;
  generator.start(ffmpeg_, {
    "-v", "error", "-f", "lavfi", "-i", "color=c=red:s=160x90:r=24:d=8",
    "-vf", "drawbox=y=45:w=iw:h=45:color=blue:t=fill,"
      "drawbox=w=iw:h=45:color=lime:t=fill:enable='gte(t,4)',"
      "drawbox=w=14:h=ih:color=yellow:t=fill",
    "-an", "-c:v", "ffv1", clip_,
  });
  QVERIFY2(generator.waitForFinished(10000), qPrintable(generator.errorString()));
  QVERIFY2(generator.exitStatus() == QProcess::NormalExit && generator.exitCode() == 0,
    generator.readAllStandardError().constData());
  qmlRegisterType<VideoItem>("Velune.Playback", 1, 0, "VideoItem");
  qmlRegisterType<InputMonitor>("Velune.Playback", 1, 0, "InputMonitor");
  qmlRegisterType<SeekPreview>("Velune.Playback", 1, 0, "SeekPreview");
}

void PlaybackSmoke::subtitleFonts()
{
  LanguageManager language;
  QQmlApplicationEngine engine;
  language.exposeTo(engine);
  engine.rootContext()->setContextProperty(QStringLiteral("initialUrl"), QUrl{});
  engine.load(QUrl(QStringLiteral("qrc:/Main.qml")));
  QCOMPARE(engine.rootObjects().size(), 1);
  auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
  QVERIFY(window);
  auto *video = window->findChild<VideoItem *>("video");
  QVERIFY(video);
  QCOMPARE(TrackPolicy::subtitleSample({{"lang", "zho"}, {"title", "繁体"}}, "en"), QStringLiteral("繁體中文說話"));
  QCOMPARE(TrackPolicy::subtitleSample({{"lang", "jpn"}}, "en"), QStringLiteral("日本語あいうアイウ"));
  video->setPreferredSubtitleLanguage("en");
  const auto latin = video->subtitleFonts();
  QVERIFY(!latin.isEmpty());
  video->open(QUrl::fromLocalFile(clip_));
  QTRY_VERIFY(video->loaded());
  const QString subtitle = clips_.filePath("sample.srt");
  QVERIFY(writeTestSubtitle(subtitle, "汉语字体测试 English"));
  video->addTrack(QUrl::fromLocalFile(subtitle), "subtitle");
  QTRY_VERIFY(!selectedTrack(*video, u"sub").isEmpty());
  QTRY_VERIFY(video->position() > 0.3);
  video->togglePause();
  QTRY_VERIFY(video->paused());
  window->requestActivate();
  QTRY_VERIFY(window->isActive());
  QTest::keyClick(window, Qt::Key_S, Qt::ControlModifier | Qt::ShiftModifier);
  auto *selector = window->findChild<QQuickItem *>("subtitleFontSelector");
  QVERIFY(selector);
  QTRY_VERIFY(selector->isVisible());
  QVERIFY(!selector->property("editable").toBool());
  auto *popup = selector->property("popup").value<QObject *>();
  QVERIFY(popup && QMetaObject::invokeMethod(popup, "open"));
  QTRY_VERIFY(popup->property("visible").toBool());
  const auto families = video->subtitleFonts();
  QCOMPARE(selector->property("count").toInt(), families.size() + 1);
  qInfo() << "Font families for English / Chinese + English" << latin.size() << families.size();
  for (const auto &family : families) {
    QVERIFY(QFontDatabase::families().contains(family));
    QVERIFY(QRawFont::fromFont(QFont(family)).supportsCharacter(uint(u'汉')));
  }
  if (!families.isEmpty()) {
    QTRY_VERIFY(findVisualItem(*window->contentItem(), u"subtitleFontSample1"));
    auto *preview = findVisualItem(*window->contentItem(), u"subtitleFontSample1");
    QCOMPARE(preview->property("text").toString(), QStringLiteral("汉语字体测试 English"));
    QCOMPARE(preview->property("font").value<QFont>().family(), families.first());
    QVERIFY(QMetaObject::invokeMethod(selector, "activated", Q_ARG(int, 1)));
    QTRY_COMPARE(video->settings().value("sub-font").toString(), families.first());
    QTRY_COMPARE(selector->property("currentValue").toString(), families.first());
    QCOMPARE(Preferences().value("playback/subtitleFont").toString(), families.first());
    QVERIFY(QMetaObject::invokeMethod(selector, "activated", Q_ARG(int, 0)));
    QTRY_COMPARE(video->settings().value("sub-font").toString(), "sans-serif");
  }
  video->setPreferredSubtitleLanguage("zh-Hans");
}

void PlaybackSmoke::assStyles()
{
  QQuickWindow window;
  window.resize(640, 360);
  VideoItem video(window.contentItem());
  video.setSize(window.size());
  window.show();
  video.open(QUrl::fromLocalFile(clip_));
  QTRY_VERIFY(video.loaded());
  const auto file = clips_.filePath("styled.ass");
  QFile ass(file);
  QVERIFY(ass.open(QFile::WriteOnly));
  ass.write("[Script Info]\nScriptType: v4.00+\nPlayResX: 640\nPlayResY: 360\n"
            "[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n"
            "Style: Default,monospace,40,&H0000FF00,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,1,0,2,10,10,30,1\n"
            "[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
            "Dialogue: 0,0:00:00.00,0:00:07.00,Default,,0,0,0,,Subtitle preview\n");
  ass.close();
  video.addTrack(QUrl::fromLocalFile(file), "subtitle");
  QTRY_VERIFY(!selectedTrack(video, u"sub").isEmpty());
  auto pixels = [&](bool green) {
    const QImage frame = window.grabWindow();
    int matches = 0;
    for (int y = frame.height() / 2; y < frame.height(); ++y) {
      for (int x = frame.width() / 5; x < frame.width() * 4 / 5; ++x) {
        const auto p = frame.pixel(x, y);
        if (green ? qGreen(p) > 150 && qRed(p) < 80 : qRed(p) > 160 && qBlue(p) > 160 && qGreen(p) < 90)
          ++matches;
      }
    }
    return matches;
  };
  QTRY_VERIFY(pixels(true) > 10);
  video.setAssStyle("font");
  QCOMPARE(video.settings().value("assStyle").toString(), "font");
  video.setOption("sub-font", "serif");
  video.setOption("sub-color", QColor("#ffff00ff"));
  video.setOption("sub-shadow-color", QColor("#7f204060"));
  video.setOption("sub-shadow-offset", 2.5);
  video.setOption("sub-spacing", 1.5);
  video.setOption("sub-blur", 0.3);
  QTRY_COMPARE(video.settings().value("sub-shadow-offset").toDouble(), 2.5);
  QTRY_COMPARE(QColor(video.settings().value("sub-shadow-color").toString()), QColor("#7f204060"));
  QTRY_VERIFY(pixels(true) > 10);
  video.setAssStyle("force");
  QTRY_VERIFY(pixels(false) > 10);
  video.setAssStyle("strip");
  QTRY_VERIFY(pixels(false) > 10);
  QVERIFY2(video.errorMessage().isEmpty(), qPrintable(video.errorMessage()));
  VideoItem restored;
  QCOMPARE(restored.settings().value("assStyle").toString(), "strip");
  QTRY_COMPARE(restored.settings().value("sub-spacing").toDouble(), 1.5);
  QTRY_COMPARE(QColor(restored.settings().value("sub-color").toString()), QColor("#ffff00ff"));
  video.setAssStyle("scale");
  QTRY_VERIFY(pixels(true) > 10);
}

void PlaybackSmoke::onlineSubtitles()
{
  QTemporaryDir media;
  QVERIFY(media.isValid());
  const QString path = media.filePath("Sintel.2010.1080p.mkv");
  QProcess generator;
  generator.start(ffmpeg_, {"-v", "error", "-f", "lavfi", "-i", "color=red:s=160x90:r=2:d=888",
    "-an", "-c:v", "ffv1", path});
  QVERIFY(generator.waitForFinished(10000));
  QCOMPARE(generator.exitCode(), 0);
  LanguageManager language;
  QQmlApplicationEngine engine;
  language.exposeTo(engine);
  engine.rootContext()->setContextProperty(QStringLiteral("initialUrl"), QUrl{});
  engine.load(QUrl(QStringLiteral("qrc:/Main.qml")));
  QCOMPARE(engine.rootObjects().size(), 1);
  auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
  QVERIFY(window);
  auto *video = window->findChild<VideoItem *>("video");
  QVERIFY(video);
  video->setPreferredSubtitleLanguage("zh-Hans");
  auto *online = video->onlineSubtitles();
  QVERIFY(!online->automatic());
  video->open(QUrl::fromLocalFile(path));
  QTRY_VERIFY_WITH_TIMEOUT(online->available(), 5000);
  QCOMPARE(online->query(), "Sintel 2010");
  QVERIFY(!online->busy());
  window->requestActivate();
  QTRY_VERIFY(window->isActive());
  QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier | Qt::ShiftModifier);
  auto *query = findVisualItem(*window->contentItem(), u"onlineSubtitleQueryField");
  QVERIFY(query);
  QTRY_VERIFY(query->hasActiveFocus());
  QCOMPARE(query->property("text").toString(), online->query());
  QTest::keyClick(window, Qt::Key_Space);
  QTest::keyClick(window, Qt::Key_V);
  QVERIFY(!video->paused());
  QVERIFY(!online->busy());
  QVERIFY(online->results().isEmpty());

  // Opt in explicitly for the public-service probe. Only the synthetic clip's
  // fingerprints and the open short's title are ever used for this test.
  if (qEnvironmentVariableIsSet("VELUNE_TEST_PUBLIC_SUBTITLES")) {
    online->search("Sintel 2010");
    QTRY_VERIFY_WITH_TIMEOUT(!online->busy(), 15000);
    QVERIFY2(!online->results().isEmpty(), qPrintable(online->status()));
    bool loaded = false;
    for (int i = 0; i < online->results().size() && i < 3 && !loaded; ++i) {
      const auto row = online->results().at(i).toMap();
      QVERIFY(row["title"].toString().contains("Sintel", Qt::CaseInsensitive));
      online->choose(i);
      QTRY_VERIFY_WITH_TIMEOUT(!online->busy(), 12000);
      loaded = online->results().at(i).toMap().value("current").toBool();
    }
    QVERIFY2(loaded, qPrintable(online->status()));
    QTRY_VERIFY(selectedTrack(*video, u"sub").value("external").toBool());
    qInfo() << "Public-service candidates" << online->results().size() << online->status();
  } else {
    // Seed the isolated cache with a previously confirmed text track.
    const auto id = SubtitleMatch::fingerprint(path);
    QVERIFY(!id.cacheKey.isEmpty());
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/subtitles/";
    QVERIFY(QDir().mkpath(dir));
    const QByteArray payload = "1\n00:00:01,000 --> 00:00:07,000\n这是自动加载的字幕。\n";
    const auto digest = [](const QByteArray &bytes) {
      return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
    };
    const QByteArray name = "Velune-" + digest(payload) + ".srt";
    QFile file(dir + QString::fromLatin1(name));
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(payload), payload.size());
    file.close();
    QFile choice(dir + QString::fromLatin1(digest(id.cacheKey + "zh-Hans")) + ".choice");
    QVERIFY(choice.open(QIODevice::WriteOnly));
    QCOMPARE(choice.write(name), name.size());
    choice.close();
  }
  video->stop();
  QTRY_VERIFY(!online->available());
  online->setAutomatic(true);
  video->open(QUrl::fromLocalFile(path));
  QTRY_VERIFY_WITH_TIMEOUT(online->available() && !online->busy(), 6000);
  QTRY_VERIFY2_WITH_TIMEOUT(selectedTrack(*video, u"sub").value("external").toBool(),
                            qPrintable(online->status()), 2000);
  QCOMPARE(externalTracks(*video, "sub").size(), 1);
  video->setOption("sid", "no");
  QTRY_VERIFY(selectedTrack(*video, u"sub").isEmpty());
  video->stop();
  QTRY_VERIFY(!online->available());
  QVERIFY(writeTestSubtitle(media.filePath("Sintel.2010.1080p.chs.srt"), "Local subtitle"));
  video->open(QUrl::fromLocalFile(path));
  QTRY_VERIFY(online->available());
  QTRY_VERIFY(selectedTrack(*video, u"sub").value("external-filename").toString().endsWith(".chs.srt"));
  QVERIFY(!online->busy());
  QCOMPARE(externalTracks(*video, "sub").size(), 1);
  online->setAutomatic(false);
}

void PlaybackSmoke::preservesSmbUrls()
{
  const QUrl raw(QStringLiteral("smb://[2001:db8::1]/Share/file +[cut]%20%2B.mkv "));
  const QUrl encoded = MediaSource::normalizeSmbUrl(raw);
  QCOMPARE(encoded.toEncoded(),
    QByteArray("smb://[2001:db8::1]/Share/file%20%2B%5Bcut%5D%20%2B.mkv%20"));
  QCOMPARE(MediaSource::normalizeSmbUrl(encoded), encoded);
  const QUrl local = QUrl::fromLocalFile(clip_);
  QCOMPARE(MediaSource::resolve(local), local);
}

void PlaybackSmoke::resolvesSystemLanguages()
{
  const auto select = LanguageManager::matchSystemLanguages;
  QCOMPARE(select({}), QStringLiteral("en"));
  QCOMPARE(select({"fr-CA", "de-DE"}), QStringLiteral("en"));
  QCOMPARE(select({"fr-CA", "ja-JP", "en-US"}), QStringLiteral("ja"));
  QCOMPARE(select({"ko_KR", "zh-TW"}), QStringLiteral("ko"));
  QCOMPARE(select({"en-GB", "zh-Hant"}), QStringLiteral("en"));
  QCOMPARE(select({"zh-Hant"}), QStringLiteral("zh_TW"));
  QCOMPARE(select({"zh_TW.UTF-8"}), QStringLiteral("zh_TW"));
  QCOMPARE(select({"zh-HK"}), QStringLiteral("zh_TW"));
  QCOMPARE(select({"zh-MO"}), QStringLiteral("zh_TW"));
  QCOMPARE(select({"zh-Hans-HK"}), QStringLiteral("zh_CN"));
  QCOMPARE(select({"zh-Hant-CN"}), QStringLiteral("zh_TW"));
  QCOMPARE(select({"zh-SG"}), QStringLiteral("zh_CN"));
}

void PlaybackSmoke::persistsLanguage()
{
  {
    LanguageManager language;
    QCOMPARE(language.language(), QStringLiteral("system"));
    QCOMPARE(language.effectiveLanguage(),
      LanguageManager::matchSystemLanguages(QLocale::system().uiLanguages()));
    language.setLanguage(QStringLiteral("ko"));
    QCOMPARE(language.effectiveLanguage(), QStringLiteral("ko"));
    language.setLanguage(QStringLiteral("unsupported"));
    QCOMPARE(language.language(), QStringLiteral("ko"));
  }
  {
    LanguageManager restored;
    QCOMPARE(restored.language(), QStringLiteral("ko"));
    QCOMPARE(restored.effectiveLanguage(), QStringLiteral("ko"));
    restored.setLanguage(QStringLiteral("system"));
  }
}

void PlaybackSmoke::changesLanguageDuringPlayback()
{
  LanguageManager language;
  language.setLanguage(QStringLiteral("en"));
  QQmlApplicationEngine engine;
  language.exposeTo(engine);
  engine.rootContext()->setContextProperty(QStringLiteral("initialUrl"), QUrl::fromLocalFile(clip_));
  engine.load(QUrl(QStringLiteral("qrc:/Main.qml")));
  QCOMPARE(engine.rootObjects().size(), 1);
  auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().front());
  QVERIFY(window);
  auto *video = window->findChild<VideoItem *>(QStringLiteral("video"));
  QVERIFY(video);
  auto *welcomePicker = window->findChild<QQuickItem *>(QStringLiteral("welcomeLanguagePicker"));
  auto *settingsPicker = window->findChild<QQuickItem *>(QStringLiteral("settingsLanguagePicker"));
  auto *audioTab = window->findChild<QQuickItem *>(QStringLiteral("settingsTabAudio"));
  QVERIFY(welcomePicker && settingsPicker && audioTab);
  QCOMPARE(audioTab->property("text").toString(), QStringLiteral("Audio"));
  QCOMPARE(welcomePicker->property("currentValue").toString(), QStringLiteral("en"));
  QTRY_VERIFY_WITH_TIMEOUT(video->loaded() && video->position() > 0.1, 5000);
  const double position = video->position();
  QSignalSpy idleChanges(video, &VideoItem::idleChanged);
  QSignalSpy loadedChanges(video, &VideoItem::loadedChanged);

  language.setLanguage(QStringLiteral("zh_CN"));
  QTRY_COMPARE(audioTab->property("text").toString(), QStringLiteral("音频"));
  QCOMPARE(settingsPicker->property("currentValue").toString(), QStringLiteral("zh_CN"));
  for (const auto &locale : {QStringLiteral("zh_TW"), QStringLiteral("ja"), QStringLiteral("ko")}) {
    language.setLanguage(locale);
    QCOMPARE(language.effectiveLanguage(), locale);
    const QString label = QCoreApplication::translate("PlaybackSettings", "音频");
    QVERIFY(label != QStringLiteral("音频") && label != QStringLiteral("Audio"));
    QTRY_COMPARE(audioTab->property("text").toString(), label);
  }
  language.setLanguage(QStringLiteral("en"));
  QTRY_COMPARE(audioTab->property("text").toString(), QStringLiteral("Audio"));
  QTRY_VERIFY_WITH_TIMEOUT(video->position() > position + 0.1, 5000);
  QVERIFY(video->loaded() && !video->idle() && !video->paused());
  QCOMPARE(idleChanges.size(), 0);
  QCOMPARE(loadedChanges.size(), 0);
  language.setLanguage(QStringLiteral("system"));
}

void PlaybackSmoke::playsSeeksAndRecovers()
{
  const QString secondClip = clips_.filePath(QStringLiteral("second clip.mkv"));
  QVERIFY(QFile::copy(clip_, secondClip));
  LanguageManager language;
  QQmlApplicationEngine engine;
  language.exposeTo(engine);
  const QUrl url = QUrl::fromLocalFile(clip_);
  engine.rootContext()->setContextProperty(QStringLiteral("initialUrl"), url);
  engine.load(QUrl(QStringLiteral("qrc:/Main.qml")));
  QCOMPARE(engine.rootObjects().size(), 1);
  auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().front());
  QVERIFY(window);
  QCOMPARE(window->type(), Qt::Window);
  QVERIFY(!window->flags().testAnyFlags(Qt::FramelessWindowHint | Qt::CustomizeWindowHint));
  auto *video = window->findChild<VideoItem *>(QStringLiteral("video"));
  QVERIFY(video);
  auto *welcome = window->findChild<QQuickItem *>(QStringLiteral("welcome"));
  QVERIFY(welcome);
  QTRY_VERIFY_WITH_TIMEOUT(window->isExposed(), 5000);
  QTRY_VERIFY2_WITH_TIMEOUT(video->loaded(), qPrintable(video->errorMessage()), 5000);
  QVERIFY(!video->idle());
  QVERIFY(!welcome->isVisible());
  QTRY_VERIFY_WITH_TIMEOUT(video->duration() > 7.5, 5000);
  QTRY_VERIFY_WITH_TIMEOUT(video->position() > 0.1, 5000);
  QTRY_VERIFY_WITH_TIMEOUT(showsFrame(*window, Qt::red), 5000);

  video->togglePause();
  QTRY_VERIFY_WITH_TIMEOUT(video->paused(), 5000);
  const double pausedPosition = video->position();
  QTest::qWait(300);
  QVERIFY(std::abs(video->position() - pausedPosition) < 0.2);

  video->seek(5.0);
  QTRY_VERIFY_WITH_TIMEOUT(std::abs(video->position() - 5.0) < 0.2, 5000);
  QTRY_VERIFY_WITH_TIMEOUT(showsFrame(*window, Qt::green), 5000);
  QVERIFY(video->paused());
  video->togglePause();
  QTRY_VERIFY_WITH_TIMEOUT(!video->paused() && video->position() > 5.2, 5000);

  video->togglePause();
  QTRY_VERIFY_WITH_TIMEOUT(video->paused(), 5000);
  window->requestActivate();
  QTRY_VERIFY_WITH_TIMEOUT(window->isActive(), 5000);
  QTest::keyClick(window, Qt::Key_F);
  QTRY_COMPARE_WITH_TIMEOUT(window->visibility(), QWindow::FullScreen, 5000);

  QSignalSpy idleChanges(video, &VideoItem::idleChanged);
  video->open(QUrl::fromLocalFile(secondClip));
  QTRY_VERIFY_WITH_TIMEOUT(video->loaded() && !video->paused()
    && video->position() > 0.1 && video->position() < 2.0, 5000);
  QTRY_VERIFY_WITH_TIMEOUT(showsFrame(*window, Qt::red), 5000);
  QCOMPARE(idleChanges.size(), 0);
  QCOMPARE(window->visibility(), QWindow::FullScreen);
  QVERIFY(!welcome->isVisible());

  QTest::keyClick(window, Qt::Key_Escape);
  QTRY_COMPARE_WITH_TIMEOUT(window->visibility(), QWindow::Windowed, 5000);

  video->open(QUrl::fromLocalFile(clips_.filePath(QStringLiteral("missing.mkv"))));
  QTRY_VERIFY_WITH_TIMEOUT(!video->errorMessage().isEmpty(), 5000);
  QTRY_VERIFY_WITH_TIMEOUT(video->idle() && !video->loaded(), 5000);
  auto *errorDialog = window->findChild<QObject *>(QStringLiteral("errorDialog"));
  QVERIFY(errorDialog);
  QTRY_VERIFY_WITH_TIMEOUT(errorDialog->property("visible").toBool(), 5000);

  video->open(url);
  QTRY_VERIFY2_WITH_TIMEOUT(video->loaded(), qPrintable(video->errorMessage()), 5000);
  QVERIFY(video->errorMessage().isEmpty());
  QTRY_VERIFY_WITH_TIMEOUT(!errorDialog->property("visible").toBool(), 5000);

  QTest::keyClick(window, Qt::Key_F);
  QTRY_COMPARE_WITH_TIMEOUT(window->visibility(), QWindow::FullScreen, 5000);
  video->stop();
  QTRY_VERIFY_WITH_TIMEOUT(video->idle() && !video->loaded(), 5000);
  QTRY_COMPARE_WITH_TIMEOUT(window->visibility(), QWindow::Windowed, 5000);
  QTRY_VERIFY_WITH_TIMEOUT(welcome->isVisible(), 5000);
}

void PlaybackSmoke::changesLayoutAndTracks()
{
  LanguageManager language;
  QQmlApplicationEngine engine;
  language.exposeTo(engine);
  engine.rootContext()->setContextProperty(QStringLiteral("initialUrl"), QUrl::fromLocalFile(clip_));
  engine.load(QUrl(QStringLiteral("qrc:/Main.qml")));
  QCOMPARE(engine.rootObjects().size(), 1);
  auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().front());
  QVERIFY(window);
  auto *video = window->findChild<VideoItem *>(QStringLiteral("video"));
  QVERIFY(video);
  QTRY_VERIFY2_WITH_TIMEOUT(video->loaded(), qPrintable(video->errorMessage()), 5000);
  video->togglePause();
  QTRY_VERIFY_WITH_TIMEOUT(video->paused(), 5000);
  window->resize(520, 420);
  QTRY_COMPARE_WITH_TIMEOUT(window->size(), QSize(520, 420), 5000);
  QTRY_VERIFY_WITH_TIMEOUT(colorsMatch(frameColorAt(*window, 0.5, 0.04), Qt::black), 5000);
  QTRY_VERIFY_WITH_TIMEOUT(colorsMatch(frameColorAt(*window, 0.03, 0.25), Qt::yellow), 5000);

  window->requestActivate();
  QTRY_VERIFY_WITH_TIMEOUT(window->isActive(), 5000);
  QTest::mouseMove(window, QPoint(window->width() / 2, window->height() / 2));
  auto *settingsButton = window->findChild<QQuickItem *>(QStringLiteral("settingsButton"));
  QVERIFY(settingsButton);
  QTRY_VERIFY_WITH_TIMEOUT(settingsButton->isVisible() && settingsButton->isEnabled(), 5000);
  clickItem(*window, *settingsButton);
  auto *sidebar = window->findChild<QQuickItem *>(QStringLiteral("settingsSidebar"));
  QVERIFY(sidebar);
  QTRY_VERIFY_WITH_TIMEOUT(sidebar->isVisible(), 5000);
  auto *layout = sidebar->findChild<QQuickItem *>(QStringLiteral("settingsTabLayout"));
  QVERIFY(layout);
  clickItem(*window, *layout);
  QTRY_COMPARE_WITH_TIMEOUT(sidebar->property("currentIndex").toInt(), 0, 5000);
  QSignalSpy renderedTab(window, &QQuickWindow::frameSwapped);
  window->update();
  QTRY_VERIFY_WITH_TIMEOUT(!renderedTab.isEmpty(), 5000);
  QQuickItem *stretch = nullptr;
  QTRY_VERIFY_WITH_TIMEOUT((stretch = findVisualItem(*sidebar, u"fitModeStretch"))
    && stretch->isVisible() && stretch->width() > 1 && stretch->height() > 1, 5000);
  QSignalSpy stretchClicks(stretch, SIGNAL(clicked()));
  clickItem(*window, *stretch);
  QTRY_COMPARE_WITH_TIMEOUT(stretchClicks.size(), 1, 5000);
  QTRY_VERIFY2_WITH_TIMEOUT(video->settings().value(QStringLiteral("fitMode")).toString()
    == QStringLiteral("stretch"), qPrintable(video->errorMessage()), 5000);
  auto *close = sidebar->findChild<QQuickItem *>(QStringLiteral("settingsCloseButton"));
  QVERIFY(close);
  clickItem(*window, *close);
  QTRY_VERIFY_WITH_TIMEOUT(!sidebar->isVisible(), 5000);
  QTRY_VERIFY_WITH_TIMEOUT(colorsMatch(frameColorAt(*window, 0.5, 0.04), Qt::red), 5000);
  QTRY_VERIFY_WITH_TIMEOUT(colorsMatch(frameColorAt(*window, 0.03, 0.25), Qt::yellow), 5000);

  video->setFitMode(QStringLiteral("fill"));
  QTRY_VERIFY_WITH_TIMEOUT(colorsMatch(frameColorAt(*window, 0.03, 0.25), Qt::red), 5000);
  QTRY_VERIFY_WITH_TIMEOUT(colorsMatch(frameColorAt(*window, 0.5, 0.04), Qt::red), 5000);

  video->setFitMode(QStringLiteral("stretch"));
  video->setCrop(QStringLiteral("80x44+40+46"));
  QTRY_VERIFY_WITH_TIMEOUT(colorsMatch(frameColorAt(*window, 0.5, 0.25), Qt::blue), 5000);
  video->setCrop({});
  QTRY_VERIFY_WITH_TIMEOUT(colorsMatch(frameColorAt(*window, 0.5, 0.25), Qt::red), 5000);

  const QString audio = clips_.filePath(QStringLiteral("external audio.wav"));
  QProcess generator;
  generator.start(ffmpeg_, {"-v", "error", "-f", "lavfi", "-i",
    "anullsrc=channel_layout=stereo:sample_rate=48000", "-t", "8", "-c:a", "pcm_s16le", audio});
  QVERIFY2(generator.waitForFinished(10000), qPrintable(generator.errorString()));
  QVERIFY2(generator.exitStatus() == QProcess::NormalExit && generator.exitCode() == 0,
    generator.readAllStandardError().constData());
  video->addTrack(QUrl::fromLocalFile(audio), QStringLiteral("audio"));
  QTRY_COMPARE_WITH_TIMEOUT(externalTracks(*video, QStringLiteral("audio")).size(), 1, 5000);

  for (const QString &name : {QStringLiteral("primary"), QStringLiteral("secondary")}) {
    QFile subtitle(clips_.filePath(name + QStringLiteral(" subtitle.srt")));
    QVERIFY(subtitle.open(QIODevice::WriteOnly));
    const QByteArray cue = "1\n00:00:01,000 --> 00:00:07,000\n" + name.toUtf8() + '\n';
    QCOMPARE(subtitle.write(cue), cue.size());
    subtitle.close();
    video->addTrack(QUrl::fromLocalFile(subtitle.fileName()), QStringLiteral("subtitle"));
  }
  QTRY_COMPARE_WITH_TIMEOUT(externalTracks(*video, QStringLiteral("sub")).size(), 2, 5000);
  const auto subtitles = externalTracks(*video, QStringLiteral("sub"));
  const auto audioTrack = externalTracks(*video, QStringLiteral("audio")).front();

  video->setOption(QStringLiteral("aid"), audioTrack);
  video->setOption(QStringLiteral("sid"), subtitles[0]);
  video->setOption(QStringLiteral("secondary-sid"), subtitles[1]);
  video->setOption(QStringLiteral("audio-delay"), 0.25);
  video->setOption(QStringLiteral("sub-delay"), -0.5);
  video->setOption(QStringLiteral("secondary-sub-delay"), 0.75);
  video->setOption(QStringLiteral("speed"), 1.25);
  video->setVolume(42);
  QTRY_COMPARE_WITH_TIMEOUT(video->settings().value(QStringLiteral("aid")).toInt(), audioTrack, 5000);
  QTRY_COMPARE_WITH_TIMEOUT(video->settings().value(QStringLiteral("sid")).toInt(), subtitles[0], 5000);
  QTRY_COMPARE_WITH_TIMEOUT(video->settings().value(QStringLiteral("secondary-sid")).toInt(), subtitles[1], 5000);
  QTRY_COMPARE_WITH_TIMEOUT(video->settings().value(QStringLiteral("audio-delay")).toDouble(), 0.25, 5000);
  QTRY_COMPARE_WITH_TIMEOUT(video->settings().value(QStringLiteral("sub-delay")).toDouble(), -0.5, 5000);
  QTRY_COMPARE_WITH_TIMEOUT(video->settings().value(QStringLiteral("secondary-sub-delay")).toDouble(), 0.75, 5000);
  QTRY_COMPARE_WITH_TIMEOUT(video->settings().value(QStringLiteral("speed")).toDouble(), 1.25, 5000);
  QTRY_COMPARE_WITH_TIMEOUT(video->volume(), 42.0, 5000);

  QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier | Qt::ShiftModifier);
  QTRY_VERIFY_WITH_TIMEOUT(sidebar->isVisible(), 5000);
  auto *audioSelector = sidebar->findChild<QQuickItem *>(QStringLiteral("audioTrackSelector"));
  auto *preferredAudio = sidebar->findChild<QQuickItem *>(QStringLiteral("preferredAudioLanguage"));
  QVERIFY(audioSelector && preferredAudio);
  QTRY_VERIFY_WITH_TIMEOUT(audioSelector->isVisible(), 5000);
  QCOMPARE(audioSelector->property("currentValue").toInt(), audioTrack);
  QTRY_VERIFY(preferredAudio->isVisible());
  QCOMPARE(preferredAudio->property("currentValue").toString(), QStringLiteral("en"));

  QTest::keyClick(window, Qt::Key_S, Qt::ControlModifier | Qt::ShiftModifier);
  auto *primarySelector = sidebar->findChild<QQuickItem *>(QStringLiteral("subtitleTrackSelector"));
  auto *secondarySelector = sidebar->findChild<QQuickItem *>(QStringLiteral("secondarySubtitleTrackSelector"));
  auto *preferredSubtitle = sidebar->findChild<QQuickItem *>(QStringLiteral("preferredSubtitleLanguage"));
  QVERIFY(primarySelector && secondarySelector && preferredSubtitle);
  QTRY_VERIFY_WITH_TIMEOUT(primarySelector->isVisible() && secondarySelector->isVisible(), 5000);
  QCOMPARE(primarySelector->property("currentValue").toInt(), subtitles[0]);
  QCOMPARE(secondarySelector->property("currentValue").toInt(), subtitles[1]);
  QTRY_VERIFY(preferredSubtitle->isVisible());
  QCOMPARE(preferredSubtitle->property("currentValue").toString(), QStringLiteral("zh-Hans"));
}

void PlaybackSmoke::playsAndEditsPlaylist()
{
  const QString first = clips_.filePath(QStringLiteral("A first.mkv"));
  const QString second = clips_.filePath(QStringLiteral("B chaptered.mkv"));
  const QString third = clips_.filePath(QStringLiteral("C third.mkv"));
  QVERIFY(QFile::copy(clip_, first));
  QVERIFY(QFile::copy(clip_, third));

  QFile metadata(clips_.filePath(QStringLiteral("chapters.txt")));
  QVERIFY(metadata.open(QIODevice::WriteOnly));
  const QByteArray chapters = ";FFMETADATA1\n[CHAPTER]\nTIMEBASE=1/1000\nSTART=0\nEND=4000\n"
    "title=Beginning\n[CHAPTER]\nTIMEBASE=1/1000\nSTART=4000\nEND=8000\ntitle=Middle\n";
  QCOMPARE(metadata.write(chapters), chapters.size());
  metadata.close();
  QProcess generator;
  generator.start(ffmpeg_, {"-v", "error", "-i", clip_, "-f", "ffmetadata", "-i", metadata.fileName(),
    "-map", "0:v", "-map_chapters", "1", "-c", "copy", second});
  QVERIFY2(generator.waitForFinished(10000), qPrintable(generator.errorString()));
  QVERIFY2(generator.exitStatus() == QProcess::NormalExit && generator.exitCode() == 0,
    generator.readAllStandardError().constData());

  LanguageManager language;
  QQmlApplicationEngine engine;
  language.exposeTo(engine);
  engine.rootContext()->setContextProperty(QStringLiteral("initialUrl"), QUrl{});
  engine.load(QUrl(QStringLiteral("qrc:/Main.qml")));
  QCOMPARE(engine.rootObjects().size(), 1);
  auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().front());
  QVERIFY(window);
  auto *video = window->findChild<VideoItem *>(QStringLiteral("video"));
  QVERIFY(video);

  const auto isPlaying = [video](int index, QStringView title) {
    return video->loaded() && video->playlistIndex() == index && video->title().contains(title)
      && !video->paused() && video->position() > 0.1;
  };
  video->openFiles({first, QUrl::fromLocalFile(second).toString()}, false);
  QTRY_VERIFY2_WITH_TIMEOUT(isPlaying(0, u"A first"), qPrintable(video->errorMessage()), 5000);
  const QStringList firstTwo = {first, second};
  QTRY_COMPARE(playlistPaths(*video), firstTwo);
  video->openFiles({third}, true);
  const QStringList original = {first, second, third};
  QTRY_COMPARE(playlistPaths(*video), original);
  const auto savedList = clips_.filePath("queue.m3u8");
  QVERIFY(video->savePlaylist(QUrl::fromLocalFile(savedList)));
  QFile saved(savedList);
  QVERIFY(saved.open(QIODevice::ReadOnly));
  QCOMPARE(saved.readAll(), QByteArray("#EXTM3U\n") + original.join('\n').toUtf8() + '\n');
  QVERIFY(!video->savePlaylist(QUrl::fromLocalFile(clip_)));
  QVERIFY(isPlaying(0, u"A first"));

  video->setLoopMode(QStringLiteral("file"));
  QTRY_COMPARE(video->loopMode(), QStringLiteral("file"));
  QVERIFY(resumeNearEnd(*video));
  QTRY_VERIFY_WITH_TIMEOUT(isPlaying(0, u"A first") && video->position() < 2.0, 5000);

  video->setLoopMode(QStringLiteral("off"));
  QTRY_COMPARE(video->loopMode(), QStringLiteral("off"));
  QVERIFY(resumeNearEnd(*video));
  QTRY_VERIFY_WITH_TIMEOUT(isPlaying(1, u"B chaptered"), 5000);
  QTRY_COMPARE(video->chapters().size(), 2);
  const auto middle = video->chapters().at(1).toMap();
  QCOMPARE(middle.value(QStringLiteral("title")).toString(), QStringLiteral("Middle"));
  QCOMPARE(middle.value(QStringLiteral("time")).toDouble(), 4.0);
  video->playChapter(1);
  QTRY_VERIFY(isPlaying(1, u"B chaptered") && video->position() >= 3.9);

  video->playIndex(2);
  QTRY_VERIFY_WITH_TIMEOUT(isPlaying(2, u"C third"), 5000);
  QTRY_VERIFY(video->chapters().isEmpty());
  video->setLoopMode(QStringLiteral("playlist"));
  QTRY_COMPARE(video->loopMode(), QStringLiteral("playlist"));
  QVERIFY(resumeNearEnd(*video));
  QTRY_VERIFY_WITH_TIMEOUT(isPlaying(0, u"A first"), 5000);
  video->setLoopMode(QStringLiteral("off"));
  QTRY_COMPARE(video->loopMode(), QStringLiteral("off"));

  QSignalSpy reloads(video, &VideoItem::loadedChanged);
  video->toggleShuffle();
  QTRY_VERIFY(video->shuffled());
  QTRY_COMPARE(playlistPaths(*video).size(), original.size());
  QStringList shuffled = playlistPaths(*video);
  shuffled.sort();
  QCOMPARE(shuffled, original);
  QVERIFY(video->playlistIndex() >= 0 && video->playlistIndex() < original.size());
  QCOMPARE(playlistPaths(*video).at(video->playlistIndex()), first);
  video->toggleShuffle();
  QTRY_VERIFY(!video->shuffled());
  QTRY_COMPARE(playlistPaths(*video), original);
  QTRY_VERIFY(isPlaying(0, u"A first"));

  video->sortPlaylist(true);
  const QStringList descending = {third, second, first};
  QTRY_COMPARE(playlistPaths(*video), descending);
  QTRY_VERIFY(isPlaying(2, u"A first"));
  video->moveItem(2, 1);
  const QStringList reordered = {third, first, second};
  QTRY_COMPARE(playlistPaths(*video), reordered);
  QTRY_VERIFY(isPlaying(1, u"A first"));
  QCOMPARE(reloads.size(), 0);

  video->previousItem();
  QTRY_VERIFY(isPlaying(0, u"C third"));
  video->nextItem();
  QTRY_VERIFY(isPlaying(1, u"A first"));
  video->removeItem(0);
  QTRY_COMPARE(playlistPaths(*video), firstTwo);
  QTRY_VERIFY(isPlaying(0, u"A first"));
  video->removeItem(0);
  const QStringList remaining = {second};
  QTRY_COMPARE(playlistPaths(*video), remaining);
  QTRY_VERIFY(isPlaying(0, u"B chaptered"));
  video->clearPlaylist();
  QTRY_VERIFY(video->playlist().isEmpty() && video->playlistIndex() == -1);
  QTRY_VERIFY(video->idle() && !video->loaded());
  QVERIFY2(video->errorMessage().isEmpty(), qPrintable(video->errorMessage()));
}

void PlaybackSmoke::hidesAndRevealsOverlays()
{
  LanguageManager language;
  QQmlApplicationEngine engine;
  language.exposeTo(engine);
  engine.rootContext()->setContextProperty(QStringLiteral("initialUrl"), QUrl::fromLocalFile(clip_));
  engine.load(QUrl(QStringLiteral("qrc:/Main.qml")));
  QCOMPARE(engine.rootObjects().size(), 1);
  auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().front());
  QVERIFY(window);
  auto *video = window->findChild<VideoItem *>(QStringLiteral("video"));
  auto *controls = window->findChild<QQuickItem *>(QStringLiteral("playbackControls"));
  auto *sidebar = window->findChild<QQuickItem *>(QStringLiteral("settingsSidebar"));
  auto *playlist = window->findChild<QQuickItem *>(QStringLiteral("playlistPanel"));
  QVERIFY(video && controls && sidebar && playlist);
  QTRY_VERIFY2_WITH_TIMEOUT(video->loaded(), qPrintable(video->errorMessage()), 5000);

  window->resize(960, 540);
  QTRY_COMPARE(window->size(), QSize(960, 540));
  window->requestActivate();
  QTRY_VERIFY(window->isActive());
  QVERIFY(sidebar->setProperty("hideDelay", 1.0));
  QVERIFY(sidebar->setProperty("autoHideControls", true));

  QTest::mouseMove(window, QPoint(120, 80));
  QTRY_VERIFY(controls->isVisible() && controls->isEnabled());
  const auto hoverThenLeave = [&](QQuickItem *item) {
    const QPoint center = item->mapToScene(item->boundingRect().center()).toPoint();
    QTest::mouseMove(window, center);
    QTest::qWait(1400); // Longer than the configured one-second delay.
    QVERIFY(item->isVisible() && controls->isVisible());
    QVERIFY(!window->property("overlaysHidden").toBool());
    QVERIFY(window->cursor().shape() != Qt::BlankCursor);
    QTest::mouseMove(window, QPoint(120, 140));
    QTest::qWait(700); // Leaving must start a fresh delay, not resume the old one.
    QVERIFY(!window->property("overlaysHidden").toBool());
    QTRY_VERIFY_WITH_TIMEOUT(window->property("overlaysHidden").toBool(), 1100);
  };
  auto *seek = window->findChild<QQuickItem *>(QStringLiteral("seekSlider"));
  QVERIFY(seek);
  hoverThenLeave(seek);
  QTRY_VERIFY(!controls->isVisible());
  QTRY_COMPARE(window->cursor().shape(), Qt::BlankCursor);
  QTest::mouseMove(window, QPoint(120, 90));
  QTRY_VERIFY(window->cursor().shape() != Qt::BlankCursor);
  QTRY_VERIFY(controls->isVisible() && controls->isEnabled());
  QVERIFY(!window->property("overlaysHidden").toBool());

  auto *settingsButton = window->findChild<QQuickItem *>(QStringLiteral("settingsButton"));
  auto *playlistButton = window->findChild<QQuickItem *>(QStringLiteral("playlistButton"));
  QVERIFY(settingsButton && playlistButton);
  clickItem(*window, *settingsButton);
  QTRY_VERIFY(sidebar->isVisible());
  hoverThenLeave(sidebar);
  QTRY_VERIFY(!sidebar->isVisible());
  QVERIFY(window->property("settingsOpen").toBool());
  QTest::keyClick(window, Qt::Key_Z);
  QTRY_VERIFY(sidebar->isVisible());
  QTest::keyClick(window, Qt::Key_Escape);
  QTRY_VERIFY(!window->property("settingsOpen").toBool());

  QVERIFY(sidebar->setProperty("hideAnimation", QStringLiteral("slide")));
  QTRY_VERIFY(playlistButton->isVisible() && playlistButton->isEnabled());
  clickItem(*window, *playlistButton);
  QTRY_VERIFY(playlist->isVisible());
  hoverThenLeave(playlist);
  QTRY_VERIFY(!playlist->isVisible());
  QVERIFY(window->property("playlistOpen").toBool());
  QTest::mouseMove(window, QPoint(120, 160));
  QTRY_VERIFY(playlist->isVisible());

  QVERIFY(sidebar->setProperty("autoHideControls", false));
  QTest::qWait(1200);
  QVERIFY(!window->property("overlaysHidden").toBool());
  QVERIFY(controls->isVisible() && playlist->isVisible());
}

void PlaybackSmoke::previewsLocalAndMountedMedia()
{
  SeekPreview preview;
  preview.setWidth(176);
  preview.request(clip_, 0);
  QTRY_VERIFY_WITH_TIMEOUT(preview.implicitHeight() > 0, 6000);
  preview.request(clip_, 4);
  preview.request(QString(), 0);
  QTest::qWait(300);
  QCOMPARE(preview.implicitHeight(), 0.0);
  preview.request(clip_, 0);
  QVERIFY(preview.implicitHeight() > 0);  // Synchronous cache hit, no new decoder job.
  // Optional integration fixture supplied by a test runner with a mounted share.
  const QString smb = qEnvironmentVariable("VELUNE_TEST_SMB_URL");
  if (smb.startsWith("smb://")) {
    preview.request(smb, 1);
    QTRY_VERIFY_WITH_TIMEOUT(preview.implicitHeight() > 0, 6500);
    preview.request(smb, 4);
    QTRY_VERIFY_WITH_TIMEOUT(preview.implicitHeight() > 0, 6500);
  }
}

void PlaybackSmoke::hdrAndControls()
{
  LanguageManager language;
  QQmlApplicationEngine engine;
  language.exposeTo(engine);
  engine.rootContext()->setContextProperty(QStringLiteral("initialUrl"), QUrl::fromLocalFile(clip_));
  engine.load(QUrl(QStringLiteral("qrc:/Main.qml")));
  QCOMPARE(engine.rootObjects().size(), 1);
  auto *video = engine.rootObjects().first()->findChild<VideoItem *>("video");
  QVERIFY(video);
  QTRY_VERIFY_WITH_TIMEOUT(video->loaded() && video->position() > 0.1, 5000);
  const auto setting = [video](const QString &name) { return video->settings().value(name).toString(); };
  QVERIFY(setting("hwdec") == "auto-safe" || setting("hwdec") == "auto");
  QTRY_COMPARE(setting("hdrSource"), QString("sdr"));
  auto *decoder = engine.rootObjects().first()->findChild<QQuickItem *>("activeDecoder");
  QVERIFY(decoder);
  const auto api = video->window()->rendererInterface()->graphicsApi();
  const auto backend = api == QSGRendererInterface::Vulkan ? QStringLiteral("Vulkan")
    : api == QSGRendererInterface::Software ? QStringLiteral("CPU") : QStringLiteral("OpenGL");
  QTRY_VERIFY(decoder->property("text").toString().endsWith(backend));
  if (qEnvironmentVariableIsSet("VELUNE_TEST_HDR10")) {
    QTRY_VERIFY(video->hdrOutput()->embeddedActive());
    QTRY_VERIFY(decoder->property("text").toString().contains("HDR10"));
    QVERIFY(!video->hdrOutput()->active());
  }
  video->togglePause();
  QTRY_VERIFY(video->paused());
  auto *tools = video->extras();
  QCOMPARE(tools->info().value("width").toInt(), 160);
  const auto before = video->position();
  tools->stepFrame(false);
  QTRY_VERIFY(video->position() > before);
  tools->toggleAB(0.2);
  tools->toggleAB(1.0);
  QCOMPARE(tools->loopA(), 0.2);
  QCOMPARE(tools->loopB(), 1.0);
  tools->clearAB();
  QCOMPARE(tools->loopA(), -1.0);
  video->setOption("hwdec", "no");
  QTRY_COMPARE(setting("hwdec"), QString("no"));
  QTRY_COMPARE(setting("hwdecCurrent"), QString("no"));
  for (const auto &transfer : {QString("pq"), QString("hlg")}) {
    const auto path = clips_.filePath(transfer + ".mkv");
    QProcess generator;
    generator.start(ffmpeg_, {"-v", "error", "-i", clip_, "-c:v", "ffv1",
      "-vf", QStringLiteral("setparams=color_primaries=bt2020:colorspace=bt2020nc:color_trc=")
        + (transfer == "pq" ? "smpte2084" : "arib-std-b67"), path});
    QVERIFY(generator.waitForFinished(10000));
    QCOMPARE(generator.exitCode(), 0);
    video->open(QUrl::fromLocalFile(path));
    QTRY_COMPARE_WITH_TIMEOUT(setting("hdrSource"), transfer, 5500);
    if (qEnvironmentVariableIsSet("VELUNE_TEST_HDR10")) {
      QTRY_COMPARE(setting("outputTransfer"), QString("pq"));
      QVERIFY(video->hdrOutput()->embeddedActive());
      QVERIFY(!video->hdrOutput()->active());
    }
    video->setOption("tone-mapping", "hable");
    QTRY_COMPARE(setting("tone-mapping"), QString("hable"));
    if (qEnvironmentVariableIsSet("VELUNE_TEST_NATIVE_OUTPUT")) {
      QVERIFY2(video->hdrOutput()->available(), "Requested native output is unavailable");
      auto *output = video->hdrOutput();
      output->open();
      QTRY_VERIFY_WITH_TIMEOUT(output->active() && !output->transfer().isEmpty(), 10000);
      qInfo() << "Native target transfer" << output->transfer();
      output->close();
      QVERIFY(!output->active());
      QTRY_VERIFY(!video->paused());
    }
  }
  video->open(QUrl::fromLocalFile(clip_));
  QTRY_VERIFY(video->loaded() && setting("hdrSource") == "sdr");
  video->setOption("tone-mapping", "auto");
  video->setOption("hwdec", "auto-safe");
  QTRY_COMPARE(setting("tone-mapping"), QString("auto"));
  QTRY_VERIFY(setting("hwdec") == "auto-safe" || setting("hwdec") == "auto");
}

void PlaybackSmoke::ranksTrackLanguages()
{
  QTemporaryDir media;
  QVERIFY(media.isValid());
  const QString stem = QStringLiteral("Sample feature");
  const QString video = media.filePath(stem + QStringLiteral(".mkv"));
  const QString exactTag = media.filePath(stem + QStringLiteral(".zh-CN.srt"));
  const QString exactAlias = media.filePath(stem + QStringLiteral(".chs.ass"));
  const QString near = media.filePath(stem + QStringLiteral(".zho.sup"));
  const QString unrelated = media.filePath(QStringLiteral("Sample features.chs.srt"));
  const QString ignoredExtension = media.filePath(stem + QStringLiteral(".chs.txt"));
  for (const QString &path : {video, exactTag, exactAlias, near, unrelated, ignoredExtension}) {
    QFile fixture(path);
    QVERIFY(fixture.open(QIODevice::WriteOnly));
  }

  const auto hans = QStringLiteral("zh-Hans");
  const auto subtitle = QStringLiteral("sub");
  const auto audio = QStringLiteral("audio");
  const auto files = TrackPolicy::externalFiles(video, hans);
  QCOMPARE(files.size(), 3);
  QVERIFY(files.contains(exactTag) && files.contains(exactAlias));
  QCOMPARE(files.back(), near);

  const QVariantMap embedded{{"id", 1}, {"type", subtitle}, {"title", QStringLiteral("简体中文")}};
  const QVariantMap genericSidecar{{"id", 2}, {"type", subtitle}, {"lang", "zho"}, {"external", true}};
  const QVariantMap exactSidecar{{"id", 3}, {"type", subtitle}, {"external-filename", exactAlias}};
  const QVariantMap forcedSidecar{{"id", 4}, {"type", subtitle}, {"lang", "zh-CN"},
    {"external", true}, {"forced", true}};
  const QVariantMap defaultAudio{{"id", 5}, {"type", audio}, {"lang", "jpn"}, {"default", true}};
  const QVariantMap englishAudio{{"id", 6}, {"type", audio}, {"lang", "eng"}};
  QCOMPARE(TrackPolicy::choose({embedded}, subtitle, hans), 1);
  QCOMPARE(TrackPolicy::choose({embedded, genericSidecar}, subtitle, hans), 2);
  QCOMPARE(TrackPolicy::choose({embedded, genericSidecar, forcedSidecar, exactSidecar}, subtitle, hans), 3);
  QCOMPARE(TrackPolicy::choose({defaultAudio, englishAudio}, audio, QStringLiteral("en")), 6);
  QCOMPARE(TrackPolicy::choose({defaultAudio, englishAudio}, audio, QStringLiteral("ko")), -1);
  QCOMPARE(TrackPolicy::choose({embedded, genericSidecar}, subtitle, {}), -1);
}

void PlaybackSmoke::selectsPreferredTracksAcrossPlaylist()
{
  QTemporaryDir media;
  QVERIFY(media.isValid());
  const QString exact = media.filePath(QStringLiteral("01 exact sidecar.mkv"));
  const QString near = media.filePath(QStringLiteral("02 near sidecar.mkv"));
  const QString embedded = media.filePath(QStringLiteral("03 embedded only.mkv"));
  const QString english = media.filePath(QStringLiteral("embedded English.srt"));
  const QString chinese = media.filePath(QStringLiteral("embedded Simplified Chinese.srt"));
  const QString exactSubtitle = QStringLiteral("01 exact sidecar.chs.srt");
  const QString nearSubtitle = QStringLiteral("02 near sidecar.zho.srt");
  QVERIFY(writeTestSubtitle(english, "Embedded English subtitle"));
  QVERIFY(writeTestSubtitle(chinese, "Embedded Simplified Chinese subtitle"));
  QVERIFY(writeTestSubtitle(media.filePath(exactSubtitle), "Exact Simplified Chinese sidecar"));
  QVERIFY(writeTestSubtitle(media.filePath(QStringLiteral("01 exact sidecar.zho.srt")), "Generic Chinese sidecar"));
  QVERIFY(writeTestSubtitle(media.filePath(nearSubtitle), "Near Chinese sidecar"));
  QVERIFY(writeTestSubtitle(media.filePath(QStringLiteral("01 exact sidecars.chs.srt")), "Unrelated sidecar"));

  QProcess generator;
  generator.start(ffmpeg_, {"-v", "error", "-i", clip_, "-f", "lavfi", "-i",
    "anullsrc=channel_layout=stereo:sample_rate=48000:duration=8", "-i", english, "-i", chinese,
    "-map", "0:v:0", "-map", "1:a:0", "-map", "1:a:0", "-map", "2:s:0", "-map", "3:s:0",
    "-c:v", "copy", "-c:a", "flac", "-c:s", "srt",
    "-metadata:s:a:0", "language=jpn", "-disposition:a:0", "default",
    "-metadata:s:a:1", "language=eng", "-disposition:a:1", "0",
    "-metadata:s:s:0", "language=eng", "-disposition:s:0", "default",
    "-metadata:s:s:1", "language=zh-Hans", "-metadata:s:s:1", "title=Simplified Chinese",
    "-disposition:s:1", "0", exact});
  QVERIFY2(generator.waitForFinished(10000), qPrintable(generator.errorString()));
  QVERIFY2(generator.exitStatus() == QProcess::NormalExit && generator.exitCode() == 0,
    generator.readAllStandardError().constData());
  QVERIFY(QFile::copy(exact, near));
  QVERIFY(QFile::copy(exact, embedded));

  LanguageManager language;
  QQmlApplicationEngine engine;
  language.exposeTo(engine);
  engine.rootContext()->setContextProperty(QStringLiteral("initialUrl"), QUrl{});
  engine.load(QUrl(QStringLiteral("qrc:/Main.qml")));
  QCOMPARE(engine.rootObjects().size(), 1);
  auto *video = engine.rootObjects().first()->findChild<VideoItem *>(QStringLiteral("video"));
  QVERIFY(video);
  QCOMPARE(video->preferredAudioLanguage(), QStringLiteral("en"));
  QCOMPARE(video->preferredSubtitleLanguage(), QStringLiteral("zh-Hans"));

  const auto selectedSubtitle = [video] { return selectedTrack(*video, u"sub"); };
  const auto selectedSidecar = [&] {
    return QFileInfo(selectedSubtitle().value(QStringLiteral("external-filename")).toString()).fileName();
  };
  const auto selectedAudioLanguage = [video] {
    return selectedTrack(*video, u"audio").value(QStringLiteral("lang")).toString();
  };
  const auto isPlaying = [video](int index, QStringView title) {
    return video->loaded() && video->playlistIndex() == index && video->title().contains(title)
      && video->position() > 0.1;
  };

  bool manualSubtitleSet = false;
  const auto disableSubtitleOnLoad = connect(video, &VideoItem::loadedChanged, video, [&] {
    if (video->loaded() && !manualSubtitleSet) {
      manualSubtitleSet = true;
      video->setOption(QStringLiteral("sid"), QStringLiteral("no"));
    }
  });
  video->openFiles({exact, near, embedded}, false);
  QTRY_VERIFY2_WITH_TIMEOUT(isPlaying(0, u"01 exact sidecar"), qPrintable(video->errorMessage()), 5000);
  disconnect(disableSubtitleOnLoad);
  QVERIFY(manualSubtitleSet);
  QTRY_COMPARE(selectedAudioLanguage(), QStringLiteral("eng"));
  QTRY_COMPARE(externalTracks(*video, QStringLiteral("sub")).size(), 2);
  QVERIFY(selectedSubtitle().isEmpty());
  video->setOption(QStringLiteral("sid"), QStringLiteral("auto"));
  QTRY_COMPARE(selectedSidecar(), exactSubtitle);

  const auto tracks = video->settings().value(QStringLiteral("tracks")).toList();
  int japaneseAudio = -1;
  for (const QVariant &entry : tracks) {
    const auto track = entry.toMap();
    if (track.value(QStringLiteral("type")).toString() == QStringLiteral("audio")
      && track.value(QStringLiteral("lang")).toString() == QStringLiteral("jpn")) {
      QVERIFY(track.value(QStringLiteral("default")).toBool());
      japaneseAudio = track.value(QStringLiteral("id")).toInt();
    }
    QVERIFY(!track.value(QStringLiteral("external-filename")).toString().endsWith(
      QStringLiteral("01 exact sidecars.chs.srt")));
  }
  QVERIFY(japaneseAudio > 0);
  video->setOption(QStringLiteral("sid"), QStringLiteral("no"));
  QTRY_VERIFY(selectedSubtitle().isEmpty());
  video->setOption(QStringLiteral("aid"), japaneseAudio);
  QTRY_COMPARE(selectedAudioLanguage(), QStringLiteral("jpn"));
  QVERIFY(selectedSubtitle().isEmpty());

  QVERIFY(resumeNearEnd(*video));
  QTRY_VERIFY_WITH_TIMEOUT(isPlaying(1, u"02 near sidecar"), 5000);
  QTRY_COMPARE(selectedAudioLanguage(), QStringLiteral("eng"));
  QTRY_COMPARE(selectedSidecar(), nearSubtitle);

  QVERIFY(resumeNearEnd(*video));
  QTRY_VERIFY_WITH_TIMEOUT(isPlaying(2, u"03 embedded only"), 5000);
  QTRY_COMPARE(selectedSubtitle().value(QStringLiteral("title")).toString(), QStringLiteral("Simplified Chinese"));
  QVERIFY(!selectedSubtitle().value(QStringLiteral("external")).toBool());
  QVERIFY(externalTracks(*video, QStringLiteral("sub")).isEmpty());
  QCOMPARE(selectedAudioLanguage(), QStringLiteral("eng"));
  QVERIFY2(video->errorMessage().isEmpty(), qPrintable(video->errorMessage()));

  video->setPreferredAudioLanguage({});
  video->setPreferredSubtitleLanguage({});
  QSignalSpy changesDuringReopen(video, &VideoItem::loadedChanged);
  video->open(QUrl::fromLocalFile(embedded));
  QTRY_VERIFY_WITH_TIMEOUT(changesDuringReopen.size() >= 2 && isPlaying(0, u"03 embedded only"), 5000);
  QTRY_COMPARE(selectedAudioLanguage(), QStringLiteral("jpn"));
  QTRY_COMPARE(selectedSubtitle().value(QStringLiteral("lang")).toString(), QStringLiteral("eng"));
  video->setPreferredAudioLanguage(QStringLiteral("en"));
  video->setPreferredSubtitleLanguage(QStringLiteral("zh-Hans"));
}

void PlaybackSmoke::persistsPreferredTrackLanguages()
{
  Preferences preferences;
  const QString audioKey = QStringLiteral("playback/audioLanguage");
  const QString subtitleKey = QStringLiteral("playback/subtitleLanguage");
  {
    VideoItem video;
    video.setPreferredAudioLanguage(QStringLiteral("ja"));
    video.setPreferredSubtitleLanguage(QStringLiteral("zh-Hant"));
    QCOMPARE(video.preferredAudioLanguage(), QStringLiteral("ja"));
    QCOMPARE(video.preferredSubtitleLanguage(), QStringLiteral("zh-Hant"));
  }
  preferences.sync();
  QCOMPARE(preferences.value(audioKey).toString(), QStringLiteral("ja"));
  QCOMPARE(preferences.value(subtitleKey).toString(), QStringLiteral("zh-Hant"));
  {
    VideoItem video;
    QCOMPARE(video.preferredAudioLanguage(), QStringLiteral("ja"));
    QCOMPARE(video.preferredSubtitleLanguage(), QStringLiteral("zh-Hant"));
    video.setPreferredAudioLanguage({});
    video.setPreferredSubtitleLanguage({});
  }
  preferences.sync();
  QVERIFY(preferences.contains(audioKey) && preferences.value(audioKey).toString().isEmpty());
  QVERIFY(preferences.contains(subtitleKey) && preferences.value(subtitleKey).toString().isEmpty());
  {
    VideoItem video;
    QVERIFY(video.preferredAudioLanguage().isEmpty());
    QVERIFY(video.preferredSubtitleLanguage().isEmpty());
  }
  preferences.remove(audioKey);
  preferences.remove(subtitleKey);
  preferences.sync();
}

int main(int argc, char *argv[])
{
  const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
  if (ffmpeg.isEmpty()) {
    qInfo("Skipping playback smoke test because ffmpeg is unavailable.");
    return 77;
  }
#ifdef Q_OS_LINUX
  if (qEnvironmentVariableIsEmpty("DISPLAY") && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY")
    && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
    qInfo("Skipping playback smoke test because no graphical display is available.");
    return 77;
  }

  // Exercise the unmapped SMB fallback deterministically without contacting a share.
  if (!qEnvironmentVariableIsSet("VELUNE_TEST_SMB_URL"))
    qputenv("GIO_USE_VFS", "local");
#endif
  QTemporaryDir config;
  if (!config.isValid()) {
    qCritical("Could not create isolated application settings for playback smoke tests.");
    return 1;
  }
  QSettings::setPath(Preferences::storageFormat, QSettings::UserScope, config.path());
  QSettings::setPath(Preferences::storageFormat, QSettings::SystemScope, config.path());
#ifdef Q_OS_LINUX
  qputenv("XDG_CACHE_HOME", QFile::encodeName(config.path()));
  qputenv("XDG_CONFIG_HOME", QFile::encodeName(config.path()));
  qputenv("XDG_CONFIG_DIRS", QFile::encodeName(config.path()));
#endif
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
  PlaybackSmoke smoke(ffmpeg);
  return QTest::qExec(&smoke, argc, argv);
}

#include "PlaybackSmoke.moc"
