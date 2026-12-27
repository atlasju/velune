#include "VideoItem.h"
#include "MediaSource.h"
#include "TrackPolicy.h"
#ifdef Q_OS_LINUX
#include "renderer/SoftwareVideoItem.h"
#ifdef VELUNE_WAYLAND_IDLE
#include "platform/linux/WaylandIdle.h"
#endif
#else
#include "renderer/OpenGLRenderer.h"
#endif
#include "renderer/VideoSurface.h"

#ifdef VELUNE_VULKAN
#include "renderer/VulkanVideoItem.h"
#endif

#include <QCollator>
#include <QColor>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QFontDatabase>
#include <QRawFont>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSet>
#include <QSaveFile>
#include <QtConcurrentRun>

#include <mpv/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <utility>

namespace {
enum PropertyId : uint64_t {
    Pause = 1,
    Position,
    CacheTime,
    Buffering,
    Duration,
    Volume,
    Title,
    Idle,
    Tracks,
    SubtitleText,
    SecondarySubtitleText,
    VideoDimensions,
    VideoTransfer,
    OutputTransfer,
    HardwareDecoder,
    KeepAspect,
    PanScan,
    Playlist,
    Chapters,
    FirstOption
};

enum class OptionType { Track, Integer, Real, Flag, Text, Aspect, Color };

struct QuickOption
{
    const char *name;
    OptionType type;
    const char *initial;
    const char *legacyName = nullptr;
    const char *mpvName = nullptr;
    const char *preferenceKey = nullptr;
};

constexpr QuickOption quickOptions[] = {
    {"vid", OptionType::Track, "auto"},
    {"aid", OptionType::Track, "auto"},
    {"sid", OptionType::Track, "auto"},
    {"secondary-sid", OptionType::Track, "no"},
    {"video-aspect-override", OptionType::Aspect, "-1"},
    {"video-rotate", OptionType::Integer, "0"},
    {"speed", OptionType::Real, "1"},
    {"hwdec", OptionType::Text, "auto-safe", nullptr, nullptr, "playback/hwdec"},
    {"tone-mapping", OptionType::Text, "auto", nullptr, nullptr, "playback/tone-mapping"},
    {"brightness", OptionType::Integer, "0"},
    {"contrast", OptionType::Integer, "0"},
    {"saturation", OptionType::Integer, "0"},
    {"gamma", OptionType::Integer, "0"},
    {"hue", OptionType::Integer, "0"},
    {"audio-delay", OptionType::Real, "0"},
    {"sub-delay", OptionType::Real, "0"},
    {"secondary-sub-delay", OptionType::Real, "0"},
    {"sub-scale", OptionType::Real, "1"},
    {"secondary-sub-scale", OptionType::Real, "1"},
    {"sub-pos", OptionType::Integer, "100"},
    {"secondary-sub-pos", OptionType::Integer, "0"},
    {"sub-visibility", OptionType::Flag, "yes"},
    {"secondary-sub-visibility", OptionType::Flag, "yes"},
    {"sub-font", OptionType::Text, "sans-serif", nullptr, nullptr, "playback/subtitleFont"},
    {"sub-font-size", OptionType::Real, "38"},
    {"sub-spacing", OptionType::Real, "0"},
    {"sub-blur", OptionType::Real, "0"},
    {"sub-bold", OptionType::Flag, "no"},
    {"sub-italic", OptionType::Flag, "no"},
    {"sub-color", OptionType::Color, "#FFFFFFFF"},
    {"sub-outline-color", OptionType::Color, "#FF000000", "sub-border-color"},
    {"sub-shadow-color", OptionType::Color, "#AF000000", "sub-shadow-color", "sub-back-color"},
    {"sub-outline-size", OptionType::Real, "1.65", "sub-border-size"},
    {"sub-shadow-offset", OptionType::Real, "0"}
};

bool subtitleStyle(const QuickOption &option)
{
    return std::strncmp(option.name, "sub-", 4) == 0 && !option.preferenceKey
        && std::strcmp(option.name, "sub-delay") && std::strcmp(option.name, "sub-pos")
        && std::strcmp(option.name, "sub-scale") && std::strcmp(option.name, "sub-visibility");
}

constexpr quint64 OptionReply = quint64{1} << 63;
constexpr quint64 GeometryOptionReply = OptionReply | 1;
constexpr quint64 SettingCommand = quint64{1} << 62;
constexpr quint64 ExternalTrackReply = OptionReply | SettingCommand;
constexpr quint64 SmbTrackReply = ExternalTrackReply | 1;
constexpr quint64 SidecarReply = quint64{1} << 59;
constexpr quint64 OnlineSubtitleReply = quint64{1} << 58;
constexpr quint64 TrackSelectionHook = 1;
const auto AudioLanguageKey = QStringLiteral("playback/audioLanguage");
const auto SubtitleLanguageKey = QStringLiteral("playback/subtitleLanguage");
constexpr std::array eqFrequencies{32, 64, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};
constexpr std::array toneMappingAlgorithms = {
    QLatin1String("auto"), QLatin1String("clip"), QLatin1String("mobius"), QLatin1String("reinhard"),
    QLatin1String("hable"), QLatin1String("bt.2390"), QLatin1String("gamma"), QLatin1String("linear")
};

bool validOptionText(const QuickOption &option, const QString &value)
{
    return !value.isEmpty() && !value.contains(u'\0')
        && (std::strcmp(option.name, "tone-mapping") != 0
            || std::find(toneMappingAlgorithms.begin(), toneMappingAlgorithms.end(), value) != toneMappingAlgorithms.end());
}

QVariant readNode(const mpv_node &node)
{
    switch (node.format) {
    case MPV_FORMAT_STRING:
        return QString::fromUtf8(node.u.string);
    case MPV_FORMAT_FLAG:
        return node.u.flag != 0;
    case MPV_FORMAT_INT64:
        return QVariant::fromValue<qlonglong>(node.u.int64);
    case MPV_FORMAT_DOUBLE:
        return node.u.double_;
    case MPV_FORMAT_NODE_ARRAY: {
        QVariantList list;
        for (int i = 0; i < node.u.list->num; ++i) {
            list.append(readNode(node.u.list->values[i]));
        }
        return list;
    }
    case MPV_FORMAT_NODE_MAP: {
        QVariantMap map;
        for (int i = 0; i < node.u.list->num; ++i) {
            map.insert(QString::fromUtf8(node.u.list->keys[i]), readNode(node.u.list->values[i]));
        }
        return map;
    }
    default:
        return {};
    }
}

QVariant settingValue(const QuickOption &option, const QVariant &value)
{
    if (!value.isValid()) {
        return {};
    }
    switch (option.type) {
    case OptionType::Flag:
        return value.metaType().id() == QMetaType::Bool
            ? value.toBool() : value.toString() == QStringLiteral("yes");
    case OptionType::Integer:
        return value.toInt();
    case OptionType::Real:
        return value.toDouble();
    case OptionType::Track:
        return value.metaType().id() == QMetaType::Bool ? QVariant(QStringLiteral("no")) : value;
    case OptionType::Aspect:
        return value.toDouble() <= -1 ? QStringLiteral("-1")
                                     : QString::number(value.toDouble(), 'g', 8);
    case OptionType::Color:
        return value.toString();
    case OptionType::Text:
        if (value.metaType().id() == QMetaType::QVariantList) {
            const auto list = value.toList();
            return list.isEmpty() ? QStringLiteral("no") : list.front().toString();
        }
        return value.toString();
    }
    return {};
}

bool validMediaUrl(const QUrl &url)
{
    return url.isValid() && !url.isEmpty() && !url.isRelative()
        && (!url.isLocalFile() || !url.toLocalFile().isEmpty());
}

QByteArray sourceArgument(const QUrl &url)
{
    return url.isLocalFile()
        ? MediaSource::mpvFilename(QFileInfo(url.toLocalFile()).absoluteFilePath())
        : url.toEncoded();
}

QString safeUrlText(QString text)
{
    static const QRegularExpression userInfo(QStringLiteral(R"(([a-zA-Z][a-zA-Z0-9+.-]*://)[^\s/?#]*@)"));
    return text.replace(userInfo, QStringLiteral("\\1"));
}

QString mediaPath(const QString &source)
{
    return source.contains(QStringLiteral("://")) && !MediaSource::isAbsoluteLocalPath(source)
        ? safeUrlText(source) : source;
}

QString mediaName(const QString &path)
{
    if (MediaSource::isAbsoluteLocalPath(path) || !path.contains(QStringLiteral("://"))) {
        const QString filename = QFileInfo(path).fileName();
        return filename.isEmpty() ? path : filename;
    }

    const QUrl url(path);
    const QString name = url.fileName();
    return name.isEmpty() ? (url.host().isEmpty() ? path : url.host()) : name;
}

QVariantList readMpvList(mpv_handle *handle, const char *property)
{
    mpv_node node{};
    if (mpv_get_property(handle, property, MPV_FORMAT_NODE, &node) < 0) {
        return {};
    }
    const auto list = readNode(node).toList();
    mpv_free_node_contents(&node);
    return list;
}

QString readMpvString(mpv_handle *handle, const char *property)
{
    char *value = mpv_get_property_string(handle, property);
    const QString text = QString::fromUtf8(value);
    mpv_free(value);
    return text;
}

template<typename Handler>
void resolveSmbAsync(QObject *owner, const QUrl &url, Handler handler)
{
    auto *watcher = new QFutureWatcher<QUrl>(owner);
    QObject::connect(watcher, &QFutureWatcher<QUrl>::finished, owner, [watcher, handler] {
        const QUrl resolved = watcher->result();
        watcher->deleteLater();
        handler(resolved);
    });
    watcher->setFuture(QtConcurrent::run([url] { return MediaSource::resolve(url); }));
}

QString smbAccessError()
{
    return VideoItem::tr("无法打开 SMB 共享。请先在系统文件管理器中连接该共享，然后重试。");
}

QString mpvError(int result)
{
    return QString::fromUtf8(mpv_error_string(result));
}
}

struct VideoItem::Playback
{
    Playback(VideoItem *item, mpv_handle *handle)
        : handle(handle), item(item)
    {
    }

    ~Playback()
    {
        // The renderer keeps Playback alive until the mpv rendering context is freed.
        mpv_terminate_destroy(handle);
    }

    void detachItem()
    {
        {
            std::scoped_lock lock(itemMutex);
            item = nullptr;
        }
        mpv_set_wakeup_callback(handle, nullptr, nullptr);
    }

    template<typename Function>
    void postToItem(Function function)
    {
        // Prevent detachment while enqueueing. Qt drops pending calls on item destruction.
        std::scoped_lock lock(itemMutex);
        if (item) {
            QMetaObject::invokeMethod(item, [target = item, function = std::move(function)] {
                function(*target);
            }, Qt::QueuedConnection);
        }
    }

    static void handleWakeup(void *data)
    {
        auto *playback = static_cast<Playback *>(data);
        playback->postToItem([](VideoItem &item) { item.processEvents(); });
    }

#ifdef VELUNE_VULKAN
    std::unique_ptr<VulkanOutput> vulkan;
#endif
    mpv_handle *const handle;
    std::atomic_bool renderReady = false;
    bool nativeCrop = false;
    std::array<const char *, std::size(quickOptions)> optionNames{};

private:
    std::mutex itemMutex;
    VideoItem *item;
};

template<typename T>
void VideoItem::updateProperty(T &property, T value, void (VideoItem::*notify)())
{
    if (property != value) {
        property = std::move(value);
        (this->*notify)();
    }
}

VideoItem::VideoItem(QQuickItem *parent)
    : QQuickItem(parent)
{
    connect(&m_online, &OnlineSubtitles::loadRequested, this, &VideoItem::loadOnlineSubtitle);
    m_preferredAudioLanguage = m_preferences.value(AudioLanguageKey, QStringLiteral("en")).toString().trimmed();
    m_preferredSubtitleLanguage = m_preferences.value(SubtitleLanguageKey, QStringLiteral("zh-Hans")).toString().trimmed();
    for (const auto &option : quickOptions) {
        m_settings.insert(QString::fromLatin1(option.name),
                          settingValue(option, QString::fromLatin1(option.initial)));
    }
    m_settings.insert(QStringLiteral("fitMode"), QStringLiteral("fit"));
    m_settings.insert(QStringLiteral("crop"), QString{});
    m_settings.insert(QStringLiteral("tracks"), QVariantList{});
    m_settings.insert(QStringLiteral("audioEq"), QVariantList(eqFrequencies.size(), 0.0));
    m_settings.insert(QStringLiteral("videoWidth"), 0);
    m_settings.insert(QStringLiteral("videoHeight"), 0);
    m_settings.insert(QStringLiteral("videoPixelAspect"), 1.0);
    m_settings.insert(QStringLiteral("videoSourceRotation"), 0);
    m_settings.insert(QStringLiteral("hwdecCurrent"), QStringLiteral("no"));
    m_settings.insert(QStringLiteral("hdrSource"), QStringLiteral("sdr"));

#ifdef Q_OS_LINUX
    const auto playingVideo = [this] {
        return m_loaded && !m_paused && m_settings.value(QStringLiteral("videoWidth")).toInt() > 0;
    };
    const auto updateIdleInhibit = [this, playingVideo] {
        m_inhibitor.setActive(m_hdrOutput.active() ? m_hdrOutput.playing() : playingVideo());
    };
#ifdef VELUNE_WAYLAND_IDLE
    auto wayland = std::make_shared<Velune::Desktop::WaylandIdle>();
    const auto updateSurface = [this, playingVideo, wayland] {
        wayland->setActive(window(), !m_hdrOutput.active() && playingVideo());
    };
    connect(this, &QQuickItem::windowChanged, this, updateSurface);
    connect(this, &VideoItem::loadedChanged, this, updateSurface);
    connect(this, &VideoItem::pausedChanged, this, updateSurface);
    connect(this, &VideoItem::settingsChanged, this, updateSurface);
    connect(&m_hdrOutput, &HdrOutput::changed, this, updateSurface);
#endif
    connect(this, &VideoItem::loadedChanged, this, updateIdleInhibit);
    connect(this, &VideoItem::pausedChanged, this, updateIdleInhibit);
    connect(this, &VideoItem::settingsChanged, this, updateIdleInhibit);
    connect(&m_hdrOutput, &HdrOutput::changed, this, updateIdleInhibit);
#endif
    auto *handle = mpv_create();
    if (!handle) {
        m_backendError = tr("Could not create the playback engine.");
        setErrorMessage(m_backendError);
        createVideoSurface();
        return;
    }

    auto playback = std::make_shared<Playback>(this, handle);
    const char *options[][2] = {
        {"vo", "libmpv"},
        {"idle", "yes"},
        {"keep-open", "yes"},
        {"config", "no"},
        {"load-scripts", "no"},
        {"input-default-bindings", "no"},
        {"osc", "no"},
        {"sub-auto", "no"},
        {"volume-max", "100"},
        {"video-timing-offset", "0"},
        {"hwdec-software-fallback", "3"},
        // The software fallback targets SDR. gpu-next uses the negotiated framebuffer.
        {"target-prim", "bt.709"},
        {"target-trc", "srgb"}
    };
    int result = 0;
    for (const auto &option : options) {
        result = mpv_set_option_string(handle, option[0], option[1]);
        if (result < 0) {
            break;
        }
    }
    if (result >= 0) {
        for (const auto &option : quickOptions) {
            if (!option.preferenceKey) {
                continue;
            }
            const QString initial = QString::fromLatin1(option.initial);
            const QString saved = m_preferences.value(QString::fromLatin1(option.preferenceKey), initial).toString();
            QString value = validOptionText(option, saved) ? saved : initial;
            result = mpv_set_option_string(handle, option.name, value.toUtf8().constData());
            if (result < 0 && value != initial) {
                value = initial;
                result = mpv_set_option_string(handle, option.name, option.initial);
            }
            if (result < 0) {
                break;
            }
            m_settings.insert(QString::fromLatin1(option.name), value);
        }
    }
    if (result >= 0) {
#ifdef VELUNE_VULKAN
        if (QQuickWindow::graphicsApi() == QSGRendererInterface::Vulkan) {
            playback->vulkan = std::make_unique<VulkanOutput>();
            result = playback->vulkan->configure(handle, [p = playback.get()] {
                p->postToItem([](VideoItem &item) { item.m_surface->update(); });
            });
        }
#endif
        if (result >= 0)
            result = mpv_initialize(handle);
    }
    if (result < 0) {
        m_backendError = tr("Could not initialize the playback engine (%1).").arg(mpvError(result));
        setErrorMessage(m_backendError);
        createVideoSurface();
        return;
    }

    m_playback = std::move(playback);
    m_extras.attach(handle);
    m_hdrOutput.attach(handle);
    mpv_set_wakeup_callback(handle, Playback::handleWakeup, m_playback.get());
    mpv_hook_add(handle, TrackSelectionHook, "on_preloaded", 0);
    mpv_observe_property(handle, Pause, "pause", MPV_FORMAT_FLAG);
    mpv_observe_property(handle, CacheTime, "demuxer-cache-time", MPV_FORMAT_DOUBLE);
    mpv_observe_property(handle, Buffering, "paused-for-cache", MPV_FORMAT_FLAG);
    mpv_observe_property(handle, Position, "time-pos", MPV_FORMAT_DOUBLE);
    mpv_observe_property(handle, Duration, "duration", MPV_FORMAT_DOUBLE);
    mpv_observe_property(handle, Volume, "volume", MPV_FORMAT_DOUBLE);
    mpv_observe_property(handle, Title, "media-title", MPV_FORMAT_STRING);
    mpv_observe_property(handle, Idle, "idle-active", MPV_FORMAT_FLAG);
    mpv_observe_property(handle, Tracks, "track-list", MPV_FORMAT_NODE);
    mpv_observe_property(handle, SubtitleText, "sub-text", MPV_FORMAT_STRING);
    mpv_observe_property(handle, SecondarySubtitleText, "secondary-sub-text", MPV_FORMAT_STRING);
    mpv_observe_property(handle, VideoDimensions, "video-dec-params", MPV_FORMAT_NODE);
    mpv_observe_property(handle, OutputTransfer, "video-target-params/gamma", MPV_FORMAT_STRING);
    mpv_observe_property(handle, VideoTransfer, "video-params/gamma", MPV_FORMAT_STRING);
    mpv_observe_property(handle, HardwareDecoder, "hwdec-current", MPV_FORMAT_STRING);
    mpv_observe_property(handle, KeepAspect, "keepaspect", MPV_FORMAT_FLAG);
    mpv_observe_property(handle, PanScan, "panscan", MPV_FORMAT_DOUBLE);
    mpv_observe_property(handle, Playlist, "playlist", MPV_FORMAT_NONE);
    mpv_observe_property(handle, Chapters, "chapter-list", MPV_FORMAT_NONE);
    for (size_t i = 0; i < std::size(quickOptions); ++i) {
        const QuickOption &option = quickOptions[i];
        const char *name = option.mpvName ? option.mpvName : option.name;
        if (option.legacyName) {
            char *current = mpv_get_property_string(handle, name);
            if (!current) {
                name = option.legacyName;
            }
            mpv_free(current);
        }
        m_playback->optionNames[i] = name;
        if (subtitleStyle(option)) {
            // Resolve the mpv version's name before restoring a saved style.
            const auto saved = m_preferences.value(QStringLiteral("subtitles/") + QString::fromLatin1(option.name));
            if (saved.isValid())
                mpv_set_property_string(handle, name, saved.toByteArray().constData());
        }
        if (!option.preferenceKey) {
            mpv_observe_property(handle, FirstOption + i, name, MPV_FORMAT_NODE);
        }
    }
    setAssStyle(m_preferences.value(QStringLiteral("subtitles/assStyle"), QStringLiteral("scale")).toString());
    char *crop = mpv_get_property_string(handle, "video-crop");
    m_playback->nativeCrop = crop != nullptr;
    mpv_free(crop);
    createVideoSurface();
}

VideoItem::~VideoItem()
{
#ifdef VELUNE_WAYLAND_IDLE
    // QQuickItem detaches from its window in the base destructor, after the
    // playback state consulted by the Wayland inhibitor has been destroyed.
    disconnect(this, &QQuickItem::windowChanged, this, nullptr);
#endif
    m_hdrOutput.reset();
    m_extras.attach(nullptr);
    if (m_playback) {
        m_playback->detachItem();
    }
}

void VideoItem::createVideoSurface()
{
    const bool vulkan = QQuickWindow::graphicsApi() == QSGRendererInterface::Vulkan;
    VideoSurface surface;
    if (m_playback) {
        // Keep the session and callback target alive until the renderer has
        // released its mpv render context.
        auto *playback = m_playback.get();
        surface = {
            .playback = std::shared_ptr<mpv_handle>(m_playback, playback->handle),
            .display = Platform::nativeDisplay(),
            .requestFrame = [playback] {
                playback->postToItem([](VideoItem &item) { item.m_surface->update(); });
            },
            .initialized = [playback, vulkan](int result) {
                playback->renderReady = result >= 0;
                playback->postToItem([result, vulkan](VideoItem &item) {
                    item.rendererInitialized(result, vulkan);
                });
            },
            .invalidated = [playback] { playback->renderReady = false; },
            .outputChanged = [playback](bool hdr) {
                playback->postToItem([hdr](VideoItem &item) {
                    item.m_hdrOutput.setEmbeddedActive(hdr);
                });
            }
        };
    }

#ifdef VELUNE_VULKAN
    if (vulkan) {
        m_surface = new VulkanVideoItem(std::move(surface), m_playback ? m_playback->vulkan.get() : nullptr, this);
    }
#endif
    if (!m_surface) {
#ifdef Q_OS_LINUX
        m_surface = new SoftwareVideoItem(std::move(surface), this);
#else
        m_surface = new OpenGLVideoItem(std::move(surface), this);
#endif
    }
    m_surface->setSize(size());
}

void VideoItem::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (m_surface && newGeometry.size() != oldGeometry.size()) {
        m_surface->setSize(newGeometry.size());
    }
}

void VideoItem::open(const QUrl &url)
{
    if (!validMediaUrl(url)) {
        setErrorMessage(tr("Choose a valid media file or URL."));
        return;
    }
    enqueueSources({MediaSource::normalizeSmbUrl(url)}, false);
}

void VideoItem::openFiles(const QStringList &sources, bool append)
{
    QList<QUrl> urls;
    urls.reserve(sources.size());
    for (const QString &source : sources) {
        urls.append(MediaSource::fromInput(source));
    }
    openUrls(std::move(urls), append);
}

bool VideoItem::openUrls(QList<QUrl> urls, bool append)
{
    if (urls.isEmpty()) {
        return false;
    }
    if (!std::all_of(urls.cbegin(), urls.cend(), validMediaUrl)) {
        setErrorMessage(tr("Choose a valid media file or URL."));
        return false;
    }
    for (QUrl &url : urls) {
        url = MediaSource::normalizeSmbUrl(std::move(url));
    }
    enqueueSources(std::move(urls), append);
    return true;
}

bool VideoItem::openKdeUrls(const QByteArray &uriList, bool append)
{
    // KUrlMimeData sends a CRLF-delimited list of QUrl::toEncoded() results.
    QList<QUrl> urls;
    for (const QByteArray &line : uriList.split('\n')) {
        const QByteArray encoded = line.trimmed();
        if (!encoded.isEmpty()) {
            urls.append(QUrl::fromEncoded(encoded, QUrl::StrictMode));
        }
    }
    return openUrls(std::move(urls), append);
}

void VideoItem::enqueueSources(QList<QUrl> sources, bool append)
{
    if (sources.isEmpty() || !m_playback || !m_backendError.isEmpty()) {
        return;
    }
    if (!append) {
        cancelPendingSources();
    }
    m_pendingOpens.enqueue({std::move(sources), append, {}});
    setErrorMessage({});
    updateIdle();
    openPendingSources();
}

void VideoItem::rendererInitialized(int result, bool vulkan)
{
    if (result < 0) {
        m_backendError = (vulkan
            ? tr("Could not initialize the Vulkan video renderer (%1). Restart with --software.")
            : tr("Could not initialize the video renderer (%1).")).arg(mpvError(result));
        cancelPendingSources();
        setErrorMessage(m_backendError);
        updateIdle();
        return;
    }
    m_backendError.clear();
    openPendingSources();
}

void VideoItem::openPendingSources()
{
    while (m_playback->renderReady && !m_pendingOpens.isEmpty() && !m_resolvingSource) {
        const auto &pending = m_pendingOpens.head();
        const bool needsResolution = pending.resolved.isEmpty()
            && std::any_of(pending.sources.begin(), pending.sources.end(), [](const QUrl &url) {
                return url.scheme() == QStringLiteral("smb");
            });
        if (!needsResolution) {
            const OpenRequest request = m_pendingOpens.dequeue();
            loadSources(request, request.resolved.isEmpty() ? request.sources : request.resolved);
            continue;
        }

        m_resolvingSource = true;
        auto *watcher = new QFutureWatcher<QList<QUrl>>(this);
        connect(watcher, &QFutureWatcher<QList<QUrl>>::finished, this,
                [this, watcher, generation = m_sourceRequest] {
            watcher->deleteLater();
            if (generation != m_sourceRequest) {
                return;
            }
            m_pendingOpens.head().resolved = watcher->result();
            m_resolvingSource = false;
            openPendingSources();
        });
        watcher->setFuture(QtConcurrent::run([sources = pending.sources] {
            QList<QUrl> resolved;
            resolved.reserve(sources.size());
            for (const QUrl &url : sources) {
                resolved.append(MediaSource::resolve(url));
            }
            return resolved;
        }));
    }
    updateIdle();
}

void VideoItem::loadSources(const OpenRequest &request, const QList<QUrl> &resolved)
{
    auto *handle = m_playback->handle;
    if (!request.append) {
        const char *stop[] = {"stop", nullptr};
        mpv_command(handle, stop);
        m_waitingForFile = false;
        setCrop({});
    }

    int64_t first = 0;
    int64_t current = -1;
    mpv_get_property(handle, "playlist-count", MPV_FORMAT_INT64, &first);
    mpv_get_property(handle, "playlist-pos", MPV_FORMAT_INT64, &current);
    for (qsizetype i = 0; i < resolved.size(); ++i) {
        const QUrl &original = request.sources.at(i);
        const bool usesSmb = original.scheme() == QStringLiteral("smb");
        const QUrl &url = resolved.at(i);
        if (usesSmb && !validMediaUrl(url)) {
            setErrorMessage(smbAccessError());
            continue;
        }
        const QByteArray source = sourceArgument(url);
        // A native network path looks local to mpv even though its data is remote.
        const bool networkMount = usesSmb && url.isLocalFile();
        const char *args[] = {"loadfile", source.constData(), "append",
                              networkMount ? "-1" : nullptr, "cache=yes", nullptr};
        const int result = mpv_command(handle, args);
        if (result < 0) {
            setErrorMessage(tr("Could not open the media (%1).").arg(mpvError(result)));
            continue;
        }

        if (usesSmb) {
            int64_t count = 0;
            mpv_get_property(handle, "playlist-count", MPV_FORMAT_INT64, &count);
            const QByteArray property = "playlist/" + QByteArray::number(count - 1) + "/id";
            int64_t id = 0;
            if (mpv_get_property(handle, property.constData(), MPV_FORMAT_INT64, &id) >= 0) {
                m_smbSources.insert(id, original.adjusted(QUrl::RemoveUserInfo));
            }
        }
    }

    updateProperty(m_shuffled, false, &VideoItem::shuffledChanged);
    int64_t count = 0;
    mpv_get_property(handle, "playlist-count", MPV_FORMAT_INT64, &count);
    if (current < 0 && first < count) {
        const QByteArray index = QByteArray::number(first);
        m_waitingForFile = playlistCommand({"playlist-play-index", index.constData()});
    }
    refreshPlaylist();
}

void VideoItem::cancelPendingSources()
{
    ++m_sourceRequest;
    m_resolvingSource = false;
    m_pendingOpens.clear();
}

bool VideoItem::playlistCommand(std::initializer_list<const char *> arguments)
{
    if (!m_playback || !m_backendError.isEmpty()) {
        return false;
    }
    QList<const char *> command(arguments);
    command.append(nullptr);
    const int result = mpv_command(m_playback->handle, command.data());
    if (result < 0) {
        setErrorMessage(tr("Could not update the playlist (%1).").arg(mpvError(result)));
    }
    return result >= 0;
}

void VideoItem::playIndex(int index)
{
    if (index < 0 || index >= m_playlist.size()) {
        return;
    }
    setErrorMessage({});
    const QByteArray row = QByteArray::number(index);
    if (playlistCommand({"playlist-play-index", row.constData()})) {
        m_waitingForFile = true;
        refreshPlaylist();
        updateIdle();
    }
}

void VideoItem::previousItem()
{
    if (m_playlistIndex > 0) {
        playIndex(m_playlistIndex - 1);
    } else if (m_playlistIndex == 0 && m_loopMode == QStringLiteral("playlist") && m_playlist.size() > 1) {
        playIndex(m_playlist.size() - 1);
    } else if (m_playlistIndex == 0) {
        seek(0);
    }
}

void VideoItem::nextItem()
{
    if (m_playlistIndex + 1 < m_playlist.size()) {
        playIndex(m_playlistIndex + 1);
    } else if (m_playlistIndex >= 0 && m_loopMode == QStringLiteral("playlist")) {
        playIndex(0);
    }
}

void VideoItem::playNext(int index)
{
    if (m_playlistIndex < 0) {
        playIndex(index);
    } else if (index != m_playlistIndex) {
        moveItem(index, index < m_playlistIndex ? m_playlistIndex : m_playlistIndex + 1);
    }
}

void VideoItem::removeItem(int index)
{
    if (index < 0 || index >= m_playlist.size()) {
        return;
    }
    const QByteArray row = QByteArray::number(index);
    if (playlistCommand({"playlist-remove", row.constData()})) {
        updateProperty(m_shuffled, false, &VideoItem::shuffledChanged);
        refreshPlaylist();
    }
}

bool VideoItem::movePlaylistEntry(int from, int to)
{
    const QByteArray source = QByteArray::number(from);
    // mpv inserts before the target entry. QML supplies the final row index.
    const QByteArray target = QByteArray::number(from < to ? to + 1 : to);
    return playlistCommand({"playlist-move", source.constData(), target.constData()});
}

void VideoItem::moveItem(int from, int to)
{
    if (from < 0 || from >= m_playlist.size() || to < 0 || to >= m_playlist.size() || from == to) {
        return;
    }
    if (movePlaylistEntry(from, to)) {
        updateProperty(m_shuffled, false, &VideoItem::shuffledChanged);
        refreshPlaylist();
    }
}

bool VideoItem::savePlaylist(const QUrl &destination) const
{
    if (!destination.isLocalFile() || m_playlist.isEmpty())
        return false;
    const QString name = destination.toLocalFile();
    if (!name.endsWith(".m3u8", Qt::CaseInsensitive) && !name.endsWith(".m3u", Qt::CaseInsensitive))
        return false;
    QSaveFile file(name);
    if (!file.open(QIODevice::WriteOnly) || file.write("#EXTM3U\n") != 8)
        return false;
    for (const auto &entry : m_playlist) {
        // Use the original sanitized URI rather than a transient desktop mount.
        const auto path = entry.toMap().value("path").toString();
        if (path.isEmpty() || path.contains(u'\r') || path.contains(u'\n'))
            return false;
        const QByteArray line = path.toUtf8() + '\n';
        if (file.write(line) != line.size())
            return false;
    }
    return file.commit();
}

namespace {
void sampleLetters(QSet<uint> &letters, const QString &text)
{
    if (letters.size() >= 64)
        return;
    for (const auto ch : text.left(1024).toUcs4()) {
        if (QChar::isLetter(ch) || QChar::isMark(ch))
            letters.insert(ch);
        if (letters.size() >= 64)
            break;
    }
}
}

QString VideoItem::subtitlePreview() const
{
    for (const auto &line : m_subtitlePreview) {
        if (!line.isEmpty())
            return line;
    }
    return {};
}

void VideoItem::setAssStyle(const QString &mode)
{
    if (!m_playback || (mode != u"scale" && mode != u"font" && mode != u"force" && mode != u"strip"))
        return;
    auto *handle = m_playback->handle;
    const auto previous = m_settings.value("assStyle", "scale").toString();
    const auto policy = [](const QString &value) {
        return value == u"font" ? QByteArray("scale") : value.toLatin1();
    };
    int result = 0;
    if (policy(mode) != policy(previous))
        result = mpv_set_property_string(handle, "sub-ass-override", policy(mode).constData());
    if (result >= 0 && (mode == u"font" || previous == u"font")) {
        // Use a native list so commas in a family name cannot inject extra overrides.
        auto value = "FontName=" + m_settings.value("sub-font").toString().toUtf8();
        mpv_node entry{};
        entry.format = MPV_FORMAT_STRING;
        entry.u.string = value.data();
        mpv_node_list list{mode == u"font" ? 1 : 0, &entry, nullptr};
        mpv_node node{};
        node.format = MPV_FORMAT_NODE_ARRAY;
        node.u.list = &list;
        result = mpv_set_property(handle, "sub-ass-style-overrides", MPV_FORMAT_NODE, &node);
        if (result == MPV_ERROR_PROPERTY_NOT_FOUND)
            result = mpv_set_property(handle, "sub-ass-force-style", MPV_FORMAT_NODE, &node);
    }
    if (result < 0) {
        mpv_set_property_string(handle, "sub-ass-override", policy(previous).constData());
        setErrorMessage(tr("Could not apply the playback setting (%1).").arg(mpvError(result)));
        return;
    }
    if (mode != previous)
        m_preferences.setValue("subtitles/assStyle", mode);
    setSettingValue(QStringLiteral("assStyle"), mode);
}

QStringList VideoItem::subtitleFonts() const
{
    // mpv has already decoded the source charset. Query the selected tracks
    // only when the picker opens so the list stays still while reading it.
    QSet<uint> letters;
    const auto tracks = m_settings.value("tracks").toList();
    for (const auto &item : tracks) {
        const auto track = item.toMap();
        if (track.value("type") != QStringLiteral("sub") || !track.value("selected").toBool())
            continue;
        const int slot = track.value("main-selection").toInt() == 1 ? 1 : 0;
        auto sample = m_subtitleLetters[slot];
        if (m_playback)
            sampleLetters(sample, readMpvString(m_playback->handle, slot ? "secondary-sub-text" : "sub-text"));
        if (sample.isEmpty())
            sampleLetters(sample, TrackPolicy::subtitleSample(track, m_preferredSubtitleLanguage));
        letters.unite(sample);
    }
    if (letters.isEmpty())
        sampleLetters(letters, TrackPolicy::subtitleSample({}, m_preferredSubtitleLanguage));

    QStringList families;
    for (const QString &family : QFontDatabase::families()) {
        if (QFontDatabase::isPrivateFamily(family) || family == QStringLiteral("sans-serif"))
            continue;
        QFont font(family);
        font.setStyleStrategy(QFont::NoFontMerging);
        const auto face = QRawFont::fromFont(font);
        if (face.isValid() && std::all_of(letters.cbegin(), letters.cend(),
                [&face](uint ch) { return face.supportsCharacter(ch); }))
            families.append(family);
    }
    return families;
}

void VideoItem::seekSubtitle(bool backwards)
{
    if (m_loaded && m_playback) {
        const char *args[] = {"sub-seek", backwards ? "-1" : "1", nullptr};
        mpv_command_async(m_playback->handle, 0, args);
    }
}

void VideoItem::clearPlaylist()
{
    stopPlayback(false);
}

void VideoItem::setLoopMode(const QString &mode)
{
    const bool file = mode == QStringLiteral("file");
    const bool playlist = mode == QStringLiteral("playlist");
    if (!m_playback || !m_backendError.isEmpty() || mode == m_loopMode
        || (!file && !playlist && mode != QStringLiteral("off"))) {
        return;
    }

    const char *inactive = playlist ? "loop-file" : "loop-playlist";
    const char *selected = playlist ? "loop-playlist" : "loop-file";
    int result = mpv_set_property_string(m_playback->handle, inactive, "no");
    if (result >= 0) {
        result = mpv_set_property_string(m_playback->handle, selected, file || playlist ? "inf" : "no");
    }
    if (result < 0) {
        setErrorMessage(tr("Could not update the playlist (%1).").arg(mpvError(result)));
        return;
    }
    updateProperty(m_loopMode, mode, &VideoItem::loopModeChanged);
}

void VideoItem::toggleShuffle()
{
    if (m_playlist.size() < 2 || !playlistCommand({m_shuffled ? "playlist-unshuffle" : "playlist-shuffle"})) {
        return;
    }
    if (!m_shuffled) {
        int64_t current = -1;
        mpv_get_property(m_playback->handle, "playlist-pos", MPV_FORMAT_INT64, &current);
        if (current > 0) {
            // Keep the playing entry first so every shuffled entry can be played next.
            movePlaylistEntry(current, 0);
        }
    }
    updateProperty(m_shuffled, !m_shuffled, &VideoItem::shuffledChanged);
    refreshPlaylist();
}

void VideoItem::sortPlaylist(bool descending)
{
    if (m_playlist.size() < 2) {
        return;
    }
    QList<int> order;
    order.reserve(m_playlist.size());
    for (int row = 0; row < m_playlist.size(); ++row) {
        order.append(row);
    }
    auto sorted = order;
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    collator.setNumericMode(true);
    std::stable_sort(sorted.begin(), sorted.end(), [this, &collator, descending](int left, int right) {
        const QString leftTitle = m_playlist.at(left).toMap().value(QStringLiteral("title")).toString();
        const QString rightTitle = m_playlist.at(right).toMap().value(QStringLiteral("title")).toString();
        const int comparison = collator.compare(leftTitle, rightTitle);
        return descending ? comparison > 0 : comparison < 0;
    });
    for (int row = 0; row < sorted.size(); ++row) {
        const int previous = order.indexOf(sorted.at(row), row);
        if (previous != row) {
            if (!movePlaylistEntry(previous, row)) {
                break;
            }
            order.move(previous, row);
        }
    }
    updateProperty(m_shuffled, false, &VideoItem::shuffledChanged);
    refreshPlaylist();
}

void VideoItem::playChapter(int index)
{
    if (!m_loaded || index < 0 || index >= m_chapters.size()) {
        return;
    }
    seek(m_chapters.at(index).toMap().value(QStringLiteral("time")).toDouble());
    if (m_paused) {
        int pause = 0;
        mpv_set_property_async(m_playback->handle, 0, "pause", MPV_FORMAT_FLAG, &pause);
    }
}

void VideoItem::togglePause()
{
    if (m_loaded && m_playback) {
        const char *args[] = {"cycle", "pause", nullptr};
        mpv_command_async(m_playback->handle, 0, args);
    }
}

void VideoItem::seek(double absoluteSeconds)
{
    if (!m_loaded || !m_playback || !std::isfinite(absoluteSeconds)) {
        return;
    }

    const double position = m_duration > 0
        ? std::clamp(absoluteSeconds, 0.0, m_duration)
        : std::max(absoluteSeconds, 0.0);
    const QByteArray time = QByteArray::number(position, 'f', 6);
    const char *args[] = {"seek", time.constData(), "absolute+exact", nullptr};
    mpv_command_async(m_playback->handle, 0, args);
}

void VideoItem::setVolume(double volume)
{
    if (m_playback && std::isfinite(volume)) {
        volume = std::clamp(volume, 0.0, 100.0);
        mpv_set_property_async(m_playback->handle, 0, "volume", MPV_FORMAT_DOUBLE, &volume);
    }
}

void VideoItem::setOption(const QString &name, const QVariant &value)
{
    if (!m_playback) {
        return;
    }

    const auto option = std::find_if(std::begin(quickOptions), std::end(quickOptions),
        [&name](const QuickOption &entry) { return name == QLatin1String(entry.name); });
    if (option == std::end(quickOptions)) {
        setErrorMessage(tr("Unknown playback setting (%1).").arg(name));
        return;
    }

    QByteArray argument;
    const QString text = value.toString().trimmed();
    switch (option->type) {
    case OptionType::Flag:
        if (value.metaType().id() == QMetaType::Bool) {
            argument = value.toBool() ? "yes" : "no";
        } else if (text == QStringLiteral("yes") || text == QStringLiteral("no")) {
            argument = text.toLatin1();
        }
        break;
    case OptionType::Integer: {
        bool valid = false;
        const int number = value.toInt(&valid);
        if (valid) {
            argument = QByteArray::number(number);
        }
        break;
    }
    case OptionType::Real: {
        bool valid = false;
        const double number = value.toDouble(&valid);
        if (valid && std::isfinite(number)) {
            argument = QByteArray::number(number, 'g', 15);
        }
        break;
    }
    case OptionType::Track: {
        bool valid = false;
        const qlonglong track = text.toLongLong(&valid);
        if (valid && track > 0) {
            argument = QByteArray::number(track);
        } else if (text == QStringLiteral("auto") || text == QStringLiteral("no")) {
            argument = text.toLatin1();
        }
        break;
    }
    case OptionType::Aspect:
        argument = text == QStringLiteral("-1") ? QByteArray("no") : text.toUtf8();
        break;
    case OptionType::Color:
        if (value.metaType().id() == QMetaType::QColor) {
            const auto color = value.value<QColor>();
            if (color.isValid()) {
                argument = color.name(QColor::HexArgb).toLatin1();
            }
        } else {
            argument = text.toUtf8();
        }
        break;
    case OptionType::Text:
        if (validOptionText(*option, text)) {
            argument = text.toUtf8();
        }
        break;
    }

    if (argument.isEmpty() || argument.contains('\0')) {
        setErrorMessage(tr("Invalid value for the playback setting %1.").arg(name));
        return;
    }
    const auto index = static_cast<size_t>(option - std::begin(quickOptions));
    const bool audio = name == QStringLiteral("aid");
    if (name == QStringLiteral("sub-visibility") && argument == "no") {
        m_online.selectionChanged();
    }
    if (audio || name == QStringLiteral("sid") || name == QStringLiteral("secondary-sid")) {
        if (!trackFileIsCurrent()) {
            return;
        }
        if (name == QStringLiteral("secondary-sid")) {
            writeMpvOption("file-local-options/secondary-sid", argument);
        } else {
            bool &manual = audio ? m_manualAudio : m_manualSubtitle;
            auto &revision = audio ? m_audioSelectionRevision : m_subtitleSelectionRevision;
            ++revision;
            manual = argument != "auto";
            if (!audio)
                m_online.selectionChanged();
            if (manual) {
                writeMpvOption(audio ? "file-local-options/aid" : "file-local-options/sid", argument);
            } else {
                selectPreferredTrack(audio, true);
            }
        }
        return;
    }
    quint64 request = 0;
    if (option->preferenceKey || subtitleStyle(*option)) {
        request = SettingCommand | ++m_nextSettingRequest;
        m_preferenceCommands.insert(request, {index, QString::fromUtf8(argument)});
    }
    writeMpvOption(m_playback->optionNames[index], argument, request);
}

void VideoItem::setPreferredAudioLanguage(const QString &language)
{
    const QString preference = language.trimmed();
    if (m_preferredAudioLanguage == preference) {
        return;
    }
    m_preferredAudioLanguage = preference;
    m_preferences.setValue(AudioLanguageKey, preference);
    m_manualAudio = false;
    ++m_audioSelectionRevision;
    selectPreferredTrack(true, true);
    emit preferredAudioLanguageChanged();
}

void VideoItem::setPreferredSubtitleLanguage(const QString &language)
{
    const QString preference = language.trimmed();
    if (m_preferredSubtitleLanguage == preference) {
        return;
    }
    m_online.setMedia({}, false);
    m_preferredSubtitleLanguage = preference;
    m_preferences.setValue(SubtitleLanguageKey, preference);
    m_manualSubtitle = false;
    ++m_subtitleSelectionRevision;
    m_rankedSidecars.clear();
    selectPreferredTrack(false, true);
    discoverSubtitles();
    emit preferredSubtitleLanguageChanged();
}

bool VideoItem::trackFileIsCurrent() const
{
    if (!m_loaded || m_waitingForFile || m_playingEntryId < 0) {
        return false;
    }
    auto *handle = m_playback->handle;
    int64_t playing = -1;
    if (mpv_get_property(handle, "playlist-playing-pos", MPV_FORMAT_INT64, &playing) < 0 || playing < 0) {
        return false;
    }
    const QByteArray property = "playlist/" + QByteArray::number(playing) + "/id";
    int64_t id = -1;
    return mpv_get_property(handle, property.constData(), MPV_FORMAT_INT64, &id) >= 0 && id == m_playingEntryId;
}

void VideoItem::selectPreferredTrack(bool audio, bool restoreAuto)
{
    if (!m_fileActive || (audio ? m_manualAudio : m_manualSubtitle)
        || (m_loaded && !trackFileIsCurrent())) {
        return;
    }
    const QString language = audio ? m_preferredAudioLanguage : m_preferredSubtitleLanguage;
    const QString type = audio ? QStringLiteral("audio") : QStringLiteral("sub");
    QVariantList candidates = readMpvList(m_playback->handle, "track-list");
    int chosen = -1;
    if (!audio) {
        // A primary preference should leave any manually selected secondary track alone.
        candidates.removeIf([this](const QVariant &candidate) {
            const auto track = candidate.toMap();
            return track.value(QStringLiteral("type")) == QStringLiteral("sub")
                && (track.value(QStringLiteral("main-selection")).toInt() == 1
                    || m_onlineTracks.contains(QDir::fromNativeSeparators(track.value(QStringLiteral("external-filename")).toString())));
        });
        for (const QString &path : m_rankedSidecars) {
            for (const auto &entry : candidates) {
                const auto track = entry.toMap();
                if (track.value(QStringLiteral("type")) == type
                    && QDir::fromNativeSeparators(track.value(QStringLiteral("external-filename")).toString()) == path) {
                    chosen = track.value(QStringLiteral("id")).toInt();
                    break;
                }
            }
            if (chosen > 0) {
                break;
            }
        }
    }
    if (chosen < 0) {
        chosen = TrackPolicy::choose(candidates, type, language);
    }
    if (chosen > 0 || restoreAuto) {
        const QByteArray value = chosen > 0 ? QByteArray::number(chosen) : QByteArray("auto");
        mpv_set_property_string(m_playback->handle,
                                audio ? "file-local-options/aid" : "file-local-options/sid", value.constData());
    }
}

void VideoItem::discoverSubtitles()
{
    const quint64 scan = ++m_subtitleScan;
    if (!trackFileIsCurrent()) {
        return;
    }

    // mpv uses the native path for files opened from a network share too.
    QString path = readMpvString(m_playback->handle, "path");
    if (!MediaSource::isAbsoluteLocalPath(path)) {
        const QUrl url(path);
        if (url.isLocalFile()) {
            path = url.toLocalFile();
        } else if (!path.isEmpty() && url.isRelative()) {
            path = QDir(readMpvString(m_playback->handle, "working-directory")).absoluteFilePath(path);
        }
    }
    if (!MediaSource::isAbsoluteLocalPath(path)) {
        return;
    }

    auto *watcher = new QFutureWatcher<QStringList>(this);
    connect(watcher, &QFutureWatcher<QStringList>::finished, this, [this, watcher, path, scan, file = m_fileGeneration] {
        watcher->deleteLater();
        if (m_subtitleScan == scan && m_fileGeneration == file && trackFileIsCurrent()) {
            loadDiscoveredSubtitles(watcher->result());
            prepareOnlineSubtitles(path);
        }
    });
    watcher->setFuture(QtConcurrent::run([path, language = m_preferredSubtitleLanguage] {
        return TrackPolicy::externalFiles(path, language);
    }));
}

void VideoItem::prepareOnlineSubtitles(const QString &path)
{
    auto *handle = m_playback->handle;
    auto tracks = readMpvList(handle, "track-list");
    bool video = false;
    tracks.removeIf([this, &video](const QVariant &item) {
        const auto track = item.toMap();
        if (track.value("type") == QStringLiteral("video") && !track.value("albumart").toBool())
            video = true;
        return track.value("type") != QStringLiteral("sub") || track.value("forced").toBool()
            || track.value("commentary").toBool() || m_onlineTracks.contains(
                QDir::fromNativeSeparators(track.value("external-filename").toString()));
    });
    if (!video)
        return;
    const bool hasSubtitle = m_preferredSubtitleLanguage.isEmpty() ? !tracks.isEmpty()
        : TrackPolicy::choose(tracks, QStringLiteral("sub"), m_preferredSubtitleLanguage) > 0;
    SubtitleMatch::Media media{path, m_preferredSubtitleLanguage};
    mpv_get_property(handle, "duration", MPV_FORMAT_DOUBLE, &media.duration);
    mpv_get_property(handle, "container-fps", MPV_FORMAT_DOUBLE, &media.fps);
    m_online.setMedia(media, !m_manualSubtitle && !hasSubtitle && m_rankedSidecars.isEmpty()
                     && readMpvString(handle, "sub-visibility") != QStringLiteral("no"));
}

bool VideoItem::selectOnlineSubtitle(const QString &path)
{
    auto *handle = m_playback->handle;
    for (const auto &item : readMpvList(handle, "track-list")) {
        const auto track = item.toMap();
        if (track.value("type") != QStringLiteral("sub")
            || QDir::fromNativeSeparators(track.value("external-filename").toString()) != path
            || track.value("main-selection").toInt() == 1)
            continue;
        const auto id = QByteArray::number(track.value("id").toInt());
        if (mpv_set_property_string(handle, "file-local-options/sid", id.constData()) < 0)
            return false;
        ++m_subtitleSelectionRevision;
        m_manualSubtitle = true;
        return true;
    }
    return false;
}

void VideoItem::loadOnlineSubtitle(const QString &path, const QString &language, quint64 ticket)
{
    if (!trackFileIsCurrent() || !m_online.active(ticket)) {
        m_online.loaded(ticket, false);
        return;
    }
    if (selectOnlineSubtitle(path)) {
        m_online.loaded(ticket, true);
        return;
    }
    // Add without selecting. The file and the user's choice can both change
    // between issuing sub-add and receiving its asynchronous command reply.
    m_onlineTracks.insert(path);
    m_pendingSubtitlePath = path;
    const auto source = MediaSource::mpvFilename(path);
    const auto lang = language.toUtf8();
    const auto title = tr("Online subtitles").toUtf8();
    const char *args[] = {"sub-add", source.constData(), "auto", title.constData(), lang.constData(), nullptr};
    if (mpv_command_async(m_playback->handle, OnlineSubtitleReply | ticket, args) < 0)
        m_online.loaded(ticket, false);
}

void VideoItem::loadDiscoveredSubtitles(const QStringList &sources)
{
    m_rankedSidecars = sources;
    auto *handle = m_playback->handle;
    QSet<QString> known;
    for (const QString &path : std::as_const(m_sidecarRequests)) {
        known.insert(path);
    }
    for (const auto &entry : readMpvList(handle, "track-list")) {
        const QString path = entry.toMap().value(QStringLiteral("external-filename")).toString();
        known.insert(QDir::fromNativeSeparators(path));
    }
    for (const QString &path : sources) {
        if (known.contains(path)) {
            continue;
        }
        if (!trackFileIsCurrent()) {
            return;
        }
        const QByteArray source = MediaSource::mpvFilename(path);
        const char *args[] = {"sub-add", source.constData(), "auto", nullptr};
        const quint64 request = SidecarReply | ++m_nextSettingRequest;
        if (mpv_command_async(handle, request, args) >= 0) {
            m_sidecarRequests.insert(request, path);
            known.insert(path);
        }
    }
    selectPreferredTrack(false);
}

void VideoItem::writeMpvOption(const char *name, const QByteArray &value, quint64 request)
{
    if (!request) {
        request = std::strcmp(name, "video-aspect-override") == 0 || std::strcmp(name, "video-rotate") == 0
            ? GeometryOptionReply : OptionReply;
    }
    const char *data = value.constData();
    const int result = mpv_set_property_async(m_playback->handle, request, name, MPV_FORMAT_STRING, &data);
    if (result < 0) {
        settingCommandReply(request, result);
    }
}

void VideoItem::setFitMode(const QString &mode)
{
    if (!m_playback) {
        return;
    }
    if (mode != QStringLiteral("fit") && mode != QStringLiteral("fill")
        && mode != QStringLiteral("stretch")) {
        setErrorMessage(tr("Unknown video fit mode (%1).").arg(mode));
        return;
    }

    writeMpvOption("panscan", mode == QStringLiteral("fill") ? "1" : "0");
    writeMpvOption("keepaspect", mode == QStringLiteral("stretch") ? "no" : "yes");
}

void VideoItem::updateFitMode()
{
    const QString mode = !m_keepAspect ? QStringLiteral("stretch")
        : m_panScan > 0.5 ? QStringLiteral("fill") : QStringLiteral("fit");
    setSettingValue(QStringLiteral("fitMode"), mode);
}

void VideoItem::updateVideoStatus()
{
    QString decoder;
    QString transfer;
    if (m_fileActive) {
        decoder = readMpvString(m_playback->handle, "hwdec-current");
        // mpv resolves container color metadata in video-params; the raw decoder parameters may still say auto.
        transfer = readMpvString(m_playback->handle, "video-params/gamma");
    }
    if (decoder.isEmpty()) {
        decoder = QStringLiteral("no");
    }
    if (transfer != QStringLiteral("pq") && transfer != QStringLiteral("hlg")) {
        transfer = QStringLiteral("sdr");
    }
    const auto decoderKey = QStringLiteral("hwdecCurrent");
    const auto hdrKey = QStringLiteral("hdrSource");
    if (m_settings.value(decoderKey) != decoder || m_settings.value(hdrKey) != transfer) {
        m_settings.insert(decoderKey, decoder);
        m_settings.insert(hdrKey, transfer);
        emit settingsChanged();
    }
}

void VideoItem::setCrop(const QString &crop)
{
    if (!m_playback) {
        return;
    }

    const QString label = crop.trimmed();
    if (label.isEmpty() || label == QStringLiteral("none") || label == QStringLiteral("reset")) {
        const QString current = m_cropCommands.isEmpty()
            ? m_settings.value(QStringLiteral("crop")).toString() : m_cropCommands.last();
        if (!current.isEmpty()) {
            applyCrop({}, {});
        }
        return;
    }

    if (m_waitingForFile || !m_pendingOpens.isEmpty()) {
        return;
    }

    const int sourceWidth = m_settings.value(QStringLiteral("videoWidth")).toInt();
    const int sourceHeight = m_settings.value(QStringLiteral("videoHeight")).toInt();
    if (!m_loaded || sourceWidth <= 0 || sourceHeight <= 0) {
        setErrorMessage(tr("A video frame is required before cropping."));
        return;
    }

    static const QRegularExpression custom(QStringLiteral(R"(^(\d+)x(\d+)(?:\+(\d+)\+(\d+))?$)"));
    static const QRegularExpression ratio(QStringLiteral(R"(^(\d+(?:\.\d+)?):(\d+(?:\.\d+)?)$)"));
    const auto customMatch = custom.match(label);
    const auto ratioMatch = ratio.match(label);
    int width = 0;
    int height = 0;
    int x = -1;
    int y = -1;
    if (customMatch.hasMatch()) {
        width = customMatch.captured(1).toInt();
        height = customMatch.captured(2).toInt();
        if (customMatch.lastCapturedIndex() == 4) {
            bool xValid = false;
            bool yValid = false;
            x = customMatch.captured(3).toInt(&xValid);
            y = customMatch.captured(4).toInt(&yValid);
            if (!xValid || !yValid) {
                width = 0;
            }
        }
    } else if (ratioMatch.hasMatch()) {
        const double numerator = ratioMatch.captured(1).toDouble();
        const double denominator = ratioMatch.captured(2).toDouble();
        const int rotation = m_settings.value(QStringLiteral("video-rotate")).toInt()
            + m_settings.value(QStringLiteral("videoSourceRotation")).toInt();
        const double displayRatio = rotation % 180 == 0 ? numerator / denominator : denominator / numerator;
        const double pixelRatio = displayRatio / m_settings.value(QStringLiteral("videoPixelAspect")).toDouble();
        if (std::isfinite(pixelRatio) && pixelRatio > 0) {
            width = sourceWidth;
            height = sourceHeight;
            if (double(sourceWidth) / sourceHeight > pixelRatio) {
                width = std::max(1, qRound(sourceHeight * pixelRatio));
            } else {
                height = std::max(1, qRound(sourceWidth / pixelRatio));
            }
        }
    }

    if (x < 0) {
        x = (sourceWidth - width) / 2;
        y = (sourceHeight - height) / 2;
    }
    if (width <= 0 || height <= 0 || x < 0 || y < 0
        || x > sourceWidth - width || y > sourceHeight - height) {
        setErrorMessage(tr("The crop rectangle must fit inside the video frame."));
        return;
    }

    const QByteArray geometry = QByteArray::number(width) + 'x' + QByteArray::number(height)
        + '+' + QByteArray::number(x) + '+' + QByteArray::number(y);
    applyCrop(label, geometry);
}

void VideoItem::applyCrop(const QString &label, const QByteArray &geometry)
{
    const quint64 request = SettingCommand | ++m_nextSettingRequest;
    m_cropCommands.insert(request, label);
    int result;
    if (m_playback->nativeCrop) {
        const char *data = geometry.constData();
        result = mpv_set_property_async(m_playback->handle, request, "video-crop", MPV_FORMAT_STRING, &data);
    } else if (geometry.isEmpty()) {
        const char *args[] = {"vf", "remove", "@velune-crop", nullptr};
        result = mpv_command_async(m_playback->handle, request, args);
    } else {
        QByteArray parameters = geometry;
        parameters.replace('x', ':');
        parameters.replace('+', ':');
        const QByteArray filter = "@velune-crop:lavfi=[crop=" + parameters + ":exact=1]";
        const char *args[] = {"vf", "add", filter.constData(), nullptr};
        result = mpv_command_async(m_playback->handle, request, args);
    }

    if (result < 0) {
        settingCommandReply(request, result);
    }
}

void VideoItem::setAudioEq(const QVariantList &gains)
{
    if (!m_playback) {
        return;
    }
    if (gains.size() != static_cast<qsizetype>(eqFrequencies.size())) {
        setErrorMessage(tr("The audio equalizer requires ten gain values."));
        return;
    }

    QVariantList normalized;
    QByteArrayList filters;
    for (size_t i = 0; i < eqFrequencies.size(); ++i) {
        bool valid = false;
        const double gain = gains.at(i).toDouble(&valid);
        if (!valid || !std::isfinite(gain) || gain < -24 || gain > 24) {
            setErrorMessage(tr("Audio equalizer gains must be between −24 and 24 dB."));
            return;
        }
        normalized.append(gain);
        if (gain != 0) {
            filters.append("equalizer=f=" + QByteArray::number(eqFrequencies[i]) + ":t=h:w="
                + QByteArray::number(eqFrequencies[i] / 1.224744871, 'g', 12) + ":g="
                + QByteArray::number(gain, 'g', 12));
        }
    }

    const auto previous = m_equalizerCommands.isEmpty()
        ? m_settings.value(QStringLiteral("audioEq")).toList() : m_equalizerCommands.last();
    if (normalized == previous) {
        return;
    }
    const QByteArray filter = filters.isEmpty()
        ? QByteArray("@velune-eq") : "@velune-eq:lavfi=[" + filters.join(',') + ']';
    const char *args[] = {"af", filters.isEmpty() ? "remove" : "add", filter.constData(), nullptr};
    const quint64 request = SettingCommand | ++m_nextSettingRequest;
    m_equalizerCommands.insert(request, normalized);
    const int result = mpv_command_async(m_playback->handle, request, args);
    if (result < 0) {
        settingCommandReply(request, result);
    }
}

void VideoItem::addTrack(const QUrl &url, const QString &type)
{
    if (!trackFileIsCurrent()) {
        return;
    }
    const bool audio = type == QStringLiteral("audio");
    const bool subtitle = type == QStringLiteral("subtitle") || type == QStringLiteral("sub");
    if ((!audio && !subtitle) || !validMediaUrl(url)) {
        setErrorMessage(tr("Choose a valid audio or subtitle file."));
        return;
    }

    bool &manual = audio ? m_manualAudio : m_manualSubtitle;
    auto &revision = audio ? m_audioSelectionRevision : m_subtitleSelectionRevision;
    if (!audio)
        m_online.selectionChanged();
    manual = true;
    ++revision;
    if (url.scheme() == QStringLiteral("smb")) {
        resolveSmbAsync(this, MediaSource::normalizeSmbUrl(url),
            [this, audio, choice = revision, file = m_fileGeneration](const QUrl &resolved) {
                const auto revision = audio ? m_audioSelectionRevision : m_subtitleSelectionRevision;
                if (choice == revision && file == m_fileGeneration && trackFileIsCurrent()) {
                    addTrackSource(resolved, audio, true);
                }
            });
        return;
    }
    addTrackSource(url, audio);
}

void VideoItem::addTrackSource(const QUrl &url, bool audio, bool usesSmb)
{
    if (usesSmb && !validMediaUrl(url)) {
        setErrorMessage(smbAccessError());
        return;
    }
    auto *handle = m_playback->handle;
    const char *option = audio ? "file-local-options/aid" : "file-local-options/sid";
    const QByteArray current = readMpvString(handle, option).toUtf8();
    if (!current.isEmpty()) {
        // sub-add/audio-add also updates the selection. Keep that change local to the file.
        mpv_set_property_string(handle, option, current.constData());
    }
    const auto request = usesSmb ? SmbTrackReply : ExternalTrackReply;
    const QByteArray source = sourceArgument(url);
    const char *args[] = {audio ? "audio-add" : "sub-add", source.constData(), "select", nullptr};
    settingCommandReply(request, mpv_command_async(handle, request, args));
}

void VideoItem::setSettingValue(const QString &name, const QVariant &value)
{
    if (value.isValid() && m_settings.value(name) != value) {
        if (name == QStringLiteral("sid") || name == QStringLiteral("secondary-sid")) {
            const int slot = name == u"secondary-sid";
            m_subtitleLetters[slot].clear();
            m_subtitlePreview[slot].clear();
        }
        m_settings.insert(name, value);
        emit settingsChanged();
    }
}

void VideoItem::settingCommandReply(quint64 request, int result)
{
    bool refreshPausedFrame = request == GeometryOptionReply;
    if (m_cropCommands.contains(request)) {
        const QString crop = m_cropCommands.take(request);
        if (result >= 0) {
            setSettingValue(QStringLiteral("crop"), crop);
            refreshPausedFrame = m_playback->nativeCrop;
        }
    } else if (m_equalizerCommands.contains(request)) {
        const QVariantList gains = m_equalizerCommands.take(request);
        if (result >= 0) {
            setSettingValue(QStringLiteral("audioEq"), gains);
        }
    } else if (m_preferenceCommands.contains(request)) {
        const auto [index, value] = m_preferenceCommands.take(request);
        if (result >= 0) {
            const QuickOption &option = quickOptions[index];
            const auto name = QString::fromLatin1(option.name);
            if (subtitleStyle(option)) {
                m_preferences.setValue(QStringLiteral("subtitles/") + name, value);
            } else {
                m_preferences.setValue(QString::fromLatin1(option.preferenceKey), value);
                setSettingValue(name, value);
                if (name == u"sub-font" && m_settings.value("assStyle").toString() == u"font")
                    setAssStyle(QStringLiteral("font"));
            }
        }
    } else if (request == ExternalTrackReply && result < 0) {
        setErrorMessage(tr("Could not add the external track (%1).").arg(mpvError(result)));
        return;
    } else if (request == SmbTrackReply && result < 0) {
        setErrorMessage(smbAccessError());
        return;
    }
    if (result < 0) {
        setErrorMessage(tr("Could not apply the playback setting (%1).").arg(mpvError(result)));
    } else if (refreshPausedFrame && m_paused && !m_waitingForFile) {
        // mpv calculates these options for newly decoded frames.
        seek(m_position);
    }
}

void VideoItem::stop()
{
    stopPlayback(true);
}

void VideoItem::stopPlayback(bool keepPlaylist)
{
    cancelPendingSources();
    m_waitingForFile = false;
    setErrorMessage(m_backendError);
    const bool stopped = keepPlaylist ? playlistCommand({"playlist-play-index", "none"})
                                     : playlistCommand({"stop"});
    if (stopped) {
        if (!keepPlaylist) {
            updateProperty(m_shuffled, false, &VideoItem::shuffledChanged);
        }
        refreshPlaylist();
    }
    updateIdle();
}

void VideoItem::refreshPlaylist()
{
    const auto entries = readMpvList(m_playback->handle, "playlist");
    QVariantList playlist;
    playlist.reserve(entries.size());
    QSet<qint64> ids;
    int index = -1;
    for (const QVariant &entry : entries) {
        const QVariantMap data = entry.toMap();
        const qint64 id = data.value(QStringLiteral("id")).toLongLong();
        ids.insert(id);
        const QUrl original = m_smbSources.value(id);
        const QString filename = mediaPath(data.value(QStringLiteral("filename")).toString());
        const QString path = original.isEmpty() ? filename
            : original.toString(QUrl::FullyEncoded);
        const QString title = safeUrlText(data.value(QStringLiteral("title")).toString());
        if (data.value(QStringLiteral("current")).toBool()) {
            index = playlist.size();
        }
        playlist.append(QVariantMap{{QStringLiteral("title"), title.isEmpty() ? mediaName(path) : title},
                                   {QStringLiteral("path"), path},
                                   // Reuse the native path selected for playback, including GVfs mounts.
                                   {QStringLiteral("previewPath"),
                                    MediaSource::isAbsoluteLocalPath(filename) ? filename : path}});
    }
    for (auto it = m_smbSources.begin(); it != m_smbSources.end();) {
        if (ids.contains(it.key())) {
            ++it;
        } else {
            it = m_smbSources.erase(it);
        }
    }

    // Publish the rows and their current index together before notifying QML.
    const bool playlistChangedNow = m_playlist != playlist;
    const bool indexChangedNow = m_playlistIndex != index;
    m_playlist = std::move(playlist);
    m_playlistIndex = index;
    if (playlistChangedNow) {
        emit playlistChanged();
    }
    if (indexChangedNow) {
        emit playlistIndexChanged();
    }
}

void VideoItem::refreshChapters()
{
    if (!m_loaded) {
        return;
    }
    QVariantList chapters;
    for (const auto &entry : readMpvList(m_playback->handle, "chapter-list")) {
        const QVariantMap data = entry.toMap();
        bool valid = false;
        const double time = data.value(QStringLiteral("time")).toDouble(&valid);
        if (!valid || !std::isfinite(time)) {
            continue;
        }
        const QString title = data.value(QStringLiteral("title")).toString();
        chapters.append(QVariantMap{{QStringLiteral("title"), title}, {QStringLiteral("time"), time}});
    }
    updateProperty(m_chapters, std::move(chapters), &VideoItem::chaptersChanged);
}

void VideoItem::updateIdle()
{
    // mpv sends END_FILE for the previous file during replacement. Wait for
    // the core to go idle and any accepted load to start before publishing idle.
    const bool opening = !m_pendingOpens.isEmpty() || m_waitingForFile;
    updateProperty(m_idle, m_mpvIdle && !m_fileActive && !opening, &VideoItem::idleChanged);
}

void VideoItem::resetMedia()
{
    updateProperty(m_bufferedUntil, 0.0, &VideoItem::bufferChanged);
    updateProperty(m_buffering, false, &VideoItem::bufferChanged);
    m_online.setMedia({}, false);
    m_pendingSubtitlePath.clear();
    m_onlineTracks.clear();
    for (auto &line : m_subtitlePreview)
        line.clear();
    for (auto &sample : m_subtitleLetters)
        sample.clear();
    m_extras.reset();
    m_hdrOutput.reset();
    updateProperty(m_loaded, false, &VideoItem::loadedChanged);
    updateProperty(m_position, 0.0, &VideoItem::positionChanged);
    updateProperty(m_duration, 0.0, &VideoItem::durationChanged);
    updateProperty(m_title, QString{}, &VideoItem::titleChanged);
    updateProperty(m_chapters, QVariantList{}, &VideoItem::chaptersChanged);
}

void VideoItem::setErrorMessage(const QString &error)
{
    updateProperty(m_errorMessage, error, &VideoItem::errorMessageChanged);
}

void VideoItem::processEvents()
{
    bool playlistDirty = false;
    bool chaptersDirty = false;
    bool videoStatusDirty = false;
    for (;;) {
        const mpv_event *event = mpv_wait_event(m_playback->handle, 0);
        switch (event->event_id) {
        case MPV_EVENT_NONE:
            if (playlistDirty) {
                refreshPlaylist();
                if (m_mpvIdle && m_playlistIndex < 0) {
                    m_waitingForFile = false;
                }
            }
            if (chaptersDirty) {
                refreshChapters();
            }
            if (videoStatusDirty) {
                updateVideoStatus();
            }
            updateFitMode();
            updateIdle();
            return;
        case MPV_EVENT_START_FILE: {
            const auto *start = static_cast<const mpv_event_start_file *>(event->data);
            ++m_fileGeneration;
            m_playingEntryId = start ? start->playlist_entry_id : -1;
            m_rankedSidecars.clear();
            m_sidecarRequests.clear();
            m_manualAudio = false;
            m_manualSubtitle = false;
            m_waitingForFile = false;
            m_fileActive = true;
            m_activeSourceUsesSmb = start && m_smbSources.contains(start->playlist_entry_id);
            playlistDirty = true;
            videoStatusDirty = true;
            resetMedia();
            setErrorMessage({});
            setCrop({});
            int pause = 0;
            mpv_set_property_async(m_playback->handle, 0, "pause", MPV_FORMAT_FLAG, &pause);
            break;
        }
        case MPV_EVENT_FILE_LOADED:
            updateProperty(m_loaded, true, &VideoItem::loadedChanged);
            chaptersDirty = true;
            videoStatusDirty = true;
            discoverSubtitles();
            m_hdrOutput.syncTracks();
            break;
        case MPV_EVENT_END_FILE: {
            const auto *end = static_cast<mpv_event_end_file *>(event->data);
            const int error = end->reason == MPV_END_FILE_REASON_ERROR ? end->error : 0;
            m_fileActive = false;
            resetMedia();
            playlistDirty = true;
            videoStatusDirty = true;
            if (error < 0 && !m_waitingForFile && m_pendingOpens.isEmpty()) {
                setErrorMessage(m_activeSourceUsesSmb
                    ? smbAccessError()
                    : tr("Could not play the media (%1).").arg(mpvError(error)));
            }
            break;
        }
        case MPV_EVENT_HOOK: {
            const auto *hook = static_cast<const mpv_event_hook *>(event->data);
            if (event->reply_userdata == TrackSelectionHook) {
                selectPreferredTrack(true);
                selectPreferredTrack(false);
            }
            mpv_hook_continue(m_playback->handle, hook->id);
            break;
        }
        case MPV_EVENT_COMMAND_REPLY:
            if (m_extras.handleReply(event->reply_userdata, event->error))
                break;
            if (event->reply_userdata & OnlineSubtitleReply) {
                const auto ticket = event->reply_userdata ^ OnlineSubtitleReply;
                if (m_online.active(ticket)) {
                    const bool selected = event->error >= 0 && trackFileIsCurrent()
                        && selectOnlineSubtitle(m_pendingSubtitlePath);
                    m_online.loaded(ticket, selected);
                }
            } else if (event->reply_userdata & SidecarReply) {
                if (m_sidecarRequests.remove(event->reply_userdata) && event->error >= 0) {
                    selectPreferredTrack(false);
                }
            } else if (event->reply_userdata & SettingCommand) {
                settingCommandReply(event->reply_userdata, event->error);
            }
            break;
        case MPV_EVENT_SET_PROPERTY_REPLY:
            if (event->reply_userdata & (OptionReply | SettingCommand)) {
                settingCommandReply(event->reply_userdata, event->error);
            }
            break;
        case MPV_EVENT_PROPERTY_CHANGE: {
            const auto *property = static_cast<mpv_event_property *>(event->data);
            const auto nodeValue = [property] {
                return property->format == MPV_FORMAT_NODE
                    ? readNode(*static_cast<const mpv_node *>(property->data)) : QVariant{};
            };
            switch (event->reply_userdata) {
            case Pause:
                updateProperty(m_paused, property->format == MPV_FORMAT_FLAG
                                           && *static_cast<int *>(property->data),
                               &VideoItem::pausedChanged);
                break;
            case CacheTime:
                updateProperty(m_bufferedUntil, property->format == MPV_FORMAT_DOUBLE
                    ? *static_cast<double *>(property->data) : 0.0, &VideoItem::bufferChanged);
                break;
            case Buffering:
                updateProperty(m_buffering, property->format == MPV_FORMAT_FLAG
                    && *static_cast<int *>(property->data), &VideoItem::bufferChanged);
                break;
            case Position:
                updateProperty(m_position, property->format == MPV_FORMAT_DOUBLE
                                               ? *static_cast<double *>(property->data) : 0.0,
                               &VideoItem::positionChanged);
                break;
            case Duration:
                updateProperty(m_duration, property->format == MPV_FORMAT_DOUBLE
                                               ? *static_cast<double *>(property->data) : 0.0,
                               &VideoItem::durationChanged);
                break;
            case Volume:
                if (property->format == MPV_FORMAT_DOUBLE) {
                    updateProperty(m_volume, *static_cast<double *>(property->data), &VideoItem::volumeChanged);
                }
                break;
            case Title:
                updateProperty(m_title, property->format == MPV_FORMAT_STRING
                                   ? safeUrlText(QString::fromUtf8(*static_cast<char **>(property->data))) : QString{},
                               &VideoItem::titleChanged);
                break;
            case Idle:
                if (property->format == MPV_FORMAT_FLAG) {
                    m_mpvIdle = *static_cast<int *>(property->data);
                }
                break;
            case SubtitleText:
            case SecondarySubtitleText:
                if (property->format == MPV_FORMAT_STRING) {
                    const int slot = event->reply_userdata == SecondarySubtitleText;
                    const auto text = QString::fromUtf8(*static_cast<char **>(property->data)).left(512).simplified();
                    sampleLetters(m_subtitleLetters[slot], text);
                    if (!text.isEmpty())
                        m_subtitlePreview[slot] = text;
                }
                break;
            case Tracks:
                setSettingValue(QStringLiteral("tracks"), nodeValue().toList());
                m_hdrOutput.syncTracks();
                break;
            case OutputTransfer:
                setSettingValue(QStringLiteral("outputTransfer"), property->format == MPV_FORMAT_STRING
                    ? QString::fromUtf8(*static_cast<char **>(property->data)) : QString{});
                break;
            case VideoTransfer:
            case HardwareDecoder:
                videoStatusDirty = true;
                break;
            case VideoDimensions: {
                const auto data = nodeValue().toMap();
                const double pixelAspect = data.value(QStringLiteral("par"), 1.0).toDouble();
                const QVariant normalizedAspect = pixelAspect > 0 ? pixelAspect : 1.0;
                const QVariant rotation = data.value(QStringLiteral("rotate")).toInt();
                const QVariant width = data.value(QStringLiteral("w"), 0).toInt();
                const QVariant height = data.value(QStringLiteral("h"), 0).toInt();
                const auto widthKey = QStringLiteral("videoWidth");
                const auto heightKey = QStringLiteral("videoHeight");
                const auto aspectKey = QStringLiteral("videoPixelAspect");
                const auto rotationKey = QStringLiteral("videoSourceRotation");
                if (m_settings.value(widthKey) != width || m_settings.value(heightKey) != height
                    || m_settings.value(aspectKey) != normalizedAspect || m_settings.value(rotationKey) != rotation) {
                    m_settings.insert(widthKey, width);
                    m_settings.insert(heightKey, height);
                    m_settings.insert(aspectKey, normalizedAspect);
                    m_settings.insert(rotationKey, rotation);
                    emit settingsChanged();
                }
                break;
            }
            case KeepAspect:
                if (property->format == MPV_FORMAT_FLAG) {
                    m_keepAspect = *static_cast<int *>(property->data);
                }
                break;
            case PanScan:
                if (property->format == MPV_FORMAT_DOUBLE) {
                    m_panScan = *static_cast<double *>(property->data);
                }
                break;
            case Playlist:
                playlistDirty = true;
                break;
            case Chapters:
                chaptersDirty = true;
                break;
            default:
                if (event->reply_userdata >= FirstOption
                    && event->reply_userdata < FirstOption + std::size(quickOptions)) {
                    const QuickOption &option = quickOptions[event->reply_userdata - FirstOption];
                    setSettingValue(QString::fromLatin1(option.name), settingValue(option, nodeValue()));
                }
                break;
            }
            break;
        }
        case MPV_EVENT_SHUTDOWN:
            cancelPendingSources();
            m_waitingForFile = false;
            m_fileActive = false;
            m_mpvIdle = true;
            resetMedia();
            updateVideoStatus();
            m_backendError = tr("The playback engine stopped.");
            setErrorMessage(m_backendError);
            updateIdle();
            return;
        default:
            break;
        }
    }
}
