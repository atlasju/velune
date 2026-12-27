#ifdef VELUNE_VULKAN
#include "renderer/VulkanVideoItem.h"
#endif
#include "LanguageManager.h"
#include "InputMonitor.h"
#include "SeekPreview.h"
#include "platform/Desktop.h"
#include "playback/MediaSource.h"
#include "playback/VideoItem.h"

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QGuiApplication>
#include <QIcon>
#include <QImageReader>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QUrl>
#include <qqml.h>

#include <clocale>
#include <cstdlib>
#include <cstdio>

int main(int argc, char *argv[])
{
  QGuiApplication::setApplicationName(QStringLiteral("velune"));
  QGuiApplication::setApplicationVersion(QStringLiteral(VELUNE_VERSION));
  Velune::Desktop::prepareApplication();
  QGuiApplication app(argc, argv);
  QGuiApplication::setApplicationDisplayName(QStringLiteral("Velune"));
  const QIcon applicationIcon(QImageReader::supportedImageFormats().contains("svg")
    ? QStringLiteral(":/velune.svg") : QStringLiteral(":/velune.png"));
  QGuiApplication::setWindowIcon(applicationIcon);
  // libmpv requires the C numeric locale, which Qt may change during startup.
  std::setlocale(LC_NUMERIC, "C");

  LanguageManager languageManager;
  QCommandLineParser parser;
  parser.setApplicationDescription(QCoreApplication::translate("Cli", "Velune media player"));
  parser.addHelpOption();
  parser.addVersionOption();
  const QCommandLineOption nativeVulkan(QStringLiteral("native-vulkan"),
    QCoreApplication::translate("Cli", "Use Vulkan for the separate native playback window."));
  parser.addOption(nativeVulkan);
#ifdef VELUNE_VULKAN
  const QCommandLineOption vulkan(QStringLiteral("vulkan"),
    QCoreApplication::translate("Cli", "Use Vulkan for embedded video (default)."));
  parser.addOption(vulkan);
  const QCommandLineOption sdr(QStringLiteral("sdr"),
    QCoreApplication::translate("Cli", "Keep the main window in SDR."));
  parser.addOption(sdr);
#endif
#ifdef Q_OS_LINUX
  const QCommandLineOption software(QStringLiteral("software"),
    QCoreApplication::translate("Cli", "Use software rendering without Vulkan."));
  parser.addOption(software);
#endif
  parser.addPositionalArgument(QStringLiteral("media"),
    QCoreApplication::translate("Cli", "Open local media files or network URLs."), QStringLiteral("[media…]"));
  parser.process(app);
  if (parser.isSet(nativeVulkan))
    qputenv("VELUNE_NATIVE_VULKAN", "1");

  bool embeddedVulkan = false;
#ifdef VELUNE_VULKAN
  VulkanSetup graphics;
  if (parser.isSet(sdr))
    qputenv("VELUNE_SDR", "1");
  if (!parser.isSet(software)) {
    embeddedVulkan = graphics.enable();
    if (!embeddedVulkan)
      std::fputs("Velune: Vulkan unavailable, using software rendering.\n", stderr);
  }
#endif
  if (!embeddedVulkan)
#ifdef Q_OS_LINUX
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
#else
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
#endif

  const auto inputs = parser.positionalArguments();
  QStringList initialUrls;
  initialUrls.reserve(inputs.size());
  for (const QString &input : inputs) {
    const QUrl url = MediaSource::fromInput(input);
    if (!url.isValid() || url.isEmpty() || url.isRelative() || (url.isLocalFile() && url.toLocalFile().isEmpty())) {
      qCritical("%s", qPrintable(QCoreApplication::translate("Cli", "Expected a valid media file or URL.")));
      return EXIT_FAILURE;
    }
    initialUrls.append(url.toString(QUrl::FullyEncoded));
  }

  qmlRegisterType<VideoItem>("Velune.Playback", 1, 0, "VideoItem");
  qmlRegisterType<InputMonitor>("Velune.Playback", 1, 0, "InputMonitor");
  qmlRegisterType<SeekPreview>("Velune.Playback", 1, 0, "SeekPreview");
  QQmlApplicationEngine engine;
  languageManager.exposeTo(engine);
  engine.rootContext()->setContextProperty(QStringLiteral("initialUrls"), initialUrls);
  engine.load(QUrl(QStringLiteral("qrc:/Main.qml")));
  if (engine.rootObjects().isEmpty()) {
    return EXIT_FAILURE;
  }

  return app.exec();
}
