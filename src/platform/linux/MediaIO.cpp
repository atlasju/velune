#include <gio/gio.h>

#include "platform/MediaIO.h"
#include "playback/MediaSource.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDir>
#include <QFile>
#include <QStringDecoder>

#include <utility>

namespace MediaIO {
namespace {
struct GObjectDeleter {
    void operator()(gpointer object) const { g_object_unref(object); }
};

template<typename Type>
using GObjectPtr = std::unique_ptr<Type, GObjectDeleter>;

class GioCancellation final : public Cancellation
{
public:
    using Cancellation::Cancellation;

    GCancellable *handle() const { return m_handle.get(); }

private:
    void cancelIO() override { g_cancellable_cancel(handle()); }

    const GObjectPtr<GCancellable> m_handle{g_cancellable_new()};
};

class GioStream final : public Stream
{
public:
    GioStream(GObjectPtr<GFileInputStream> input, qint64 size, GCancellable *cancellation)
        : m_input(std::move(input)), m_size(size), m_cancellation(cancellation)
    {
    }

    qint64 read(char *bytes, qint64 count) override
    {
        return g_input_stream_read(G_INPUT_STREAM(m_input.get()), bytes, count, m_cancellation, nullptr);
    }

    qint64 seek(qint64 offset, SeekFrom from) override
    {
        const auto type = from == SeekFrom::Start ? G_SEEK_SET
            : from == SeekFrom::Current ? G_SEEK_CUR : G_SEEK_END;
        auto *stream = G_SEEKABLE(m_input.get());
        return g_seekable_seek(stream, offset, type, m_cancellation, nullptr) ? g_seekable_tell(stream) : -1;
    }

    qint64 size() const override { return m_size; }

private:
    const GObjectPtr<GFileInputStream> m_input;
    const qint64 m_size;
    GCancellable *const m_cancellation;
};

struct OpenResult {
    std::unique_ptr<Stream> stream;
    bool notMounted = false;
};

OpenResult openStream(GFile *file, const GioCancellation &cancellation)
{
    if (cancellation.interrupted()) {
        return {};
    }
    GError *error = nullptr;
    const auto cancel = cancellation.handle();
    const GObjectPtr<GFileInfo> info(g_file_query_info(file,
        G_FILE_ATTRIBUTE_STANDARD_TYPE "," G_FILE_ATTRIBUTE_STANDARD_SIZE,
        G_FILE_QUERY_INFO_NONE, cancel, &error));
    if (!info) {
        const bool notMounted = g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NOT_MOUNTED);
        g_clear_error(&error);
        return {nullptr, notMounted};
    }
    if (g_file_info_get_file_type(info.get()) != G_FILE_TYPE_REGULAR) {
        return {};
    }

    GObjectPtr<GFileInputStream> input(g_file_read(file, cancel, &error));
    if (!input) {
        const bool notMounted = g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NOT_MOUNTED);
        g_clear_error(&error);
        return {nullptr, notMounted};
    }
    if (!g_seekable_can_seek(G_SEEKABLE(input.get()))) {
        return {};
    }
    const qint64 size = g_file_info_has_attribute(info.get(), G_FILE_ATTRIBUTE_STANDARD_SIZE)
        ? g_file_info_get_size(info.get()) : -1;
    return {std::make_unique<GioStream>(std::move(input), size, cancel)};
}

bool mountGuestShare(GFile *file, const GioCancellation &cancellation)
{
    if (cancellation.interrupted()) {
        return false;
    }
    const std::unique_ptr<GMainContext, decltype(&g_main_context_unref)>
        context(g_main_context_new(), &g_main_context_unref);
    g_main_context_push_thread_default(context.get());

    const GObjectPtr<GMountOperation> operation(g_mount_operation_new());
    const auto onPassword = +[](GMountOperation *op, const char *, const char *, const char *,
                                 GAskPasswordFlags flags, gpointer) {
        if (flags & G_ASK_PASSWORD_ANONYMOUS_SUPPORTED) {
            g_mount_operation_set_anonymous(op, true);
            g_mount_operation_reply(op, G_MOUNT_OPERATION_HANDLED);
        } else {
            g_mount_operation_reply(op, G_MOUNT_OPERATION_ABORTED);
        }
    };
    g_signal_connect(operation.get(), "ask-password", G_CALLBACK(onPassword), nullptr);

    struct MountResult {
        bool finished = false;
        bool mounted = false;
    } result;
    g_file_mount_enclosing_volume(file, G_MOUNT_MOUNT_NONE, operation.get(),
        cancellation.handle(), +[](GObject *source, GAsyncResult *reply, gpointer data) {
            auto &result = *static_cast<MountResult *>(data);
            GError *error = nullptr;
            result.mounted = g_file_mount_enclosing_volume_finish(G_FILE(source), reply, &error)
                || g_error_matches(error, G_IO_ERROR, G_IO_ERROR_ALREADY_MOUNTED);
            g_clear_error(&error);
            result.finished = true;
        }, &result);
    while (!result.finished) {
        g_main_context_iteration(context.get(), true);
    }
    g_main_context_pop_thread_default(context.get());
    return result.mounted;
}

bool prefersKioFuse()
{
    for (const char *variable : {"XDG_CURRENT_DESKTOP", "XDG_SESSION_DESKTOP", "DESKTOP_SESSION"}) {
        const auto desktops = qEnvironmentVariable(variable).toLower().split(u':');
        for (const QString &desktop : desktops) {
            if (desktop == QStringLiteral("kde") || desktop.startsWith(QStringLiteral("plasma"))) {
                return true;
            }
        }
    }
    return qEnvironmentVariable("KDE_FULL_SESSION") == QStringLiteral("true");
}

QUrl resolveWithKioFuse(QUrl url)
{
    // Passwords stay on the existing SMB path. A username lets KIO find the
    // requested account's desktop login.
    if (url.host().isEmpty() || !url.password().isNull() || url.hasQuery() || url.hasFragment()) {
        return {};
    }

    const QString encodedPath = url.path(QUrl::FullyEncoded);
    if (!encodedPath.startsWith(u'/')) {
        return {};
    }
    const auto components = QStringView(encodedPath).sliced(1).split(u'/');
    if (components.size() < 2) {
        return {};
    }

    // Keep encoded delimiters out of the split and decode each filename once.
    // The last component is appended to the local path returned by KIOFuse.
    QString basename;
    QStringDecoder decoder(QStringDecoder::Utf8,
        QStringDecoder::Flag::Stateless | QStringDecoder::Flag::ConvertInitialBom);
    for (const QStringView component : components) {
        basename = decoder(QByteArray::fromPercentEncoding(component.toLatin1()));
        if (decoder.hasError() || basename.isEmpty() || basename == QStringLiteral(".")
            || basename == QStringLiteral("..") || basename.contains(u'/')
            || basename.contains(u'\\') || basename.contains(u'\0')) {
            return {};
        }
    }

    url.setPath(encodedPath.left(encodedPath.lastIndexOf(u'/')), QUrl::StrictMode);
    auto request = QDBusMessage::createMethodCall(QStringLiteral("org.kde.KIOFuse"),
        QStringLiteral("/org/kde/KIOFuse"), QStringLiteral("org.kde.KIOFuse.VFS"),
        QStringLiteral("mountUrl"));
    request << QString::fromLatin1(url.toEncoded(QUrl::FullyEncoded));
    constexpr int mountTimeoutMs = 5000;
    const QDBusReply<QString> reply = QDBusConnection::sessionBus().call(request, QDBus::Block, mountTimeoutMs);
    QString directory = reply.value();
    if (!reply.isValid() || !isAbsoluteLocalPath(directory) || directory.startsWith(QStringLiteral("//"))) {
        return {};
    }
    if (!directory.endsWith(u'/')) {
        directory += u'/';
    }
    return QUrl::fromLocalFile(directory + basename);
}
}

std::unique_ptr<Cancellation> makeCancellation(Clock::time_point deadline)
{
    return std::make_unique<GioCancellation>(deadline);
}

std::unique_ptr<Stream> openPreview(const QUrl &source, const Cancellation &cancellation)
{
    const auto &gio = static_cast<const GioCancellation &>(cancellation);
    if (source.isLocalFile()) {
        const QByteArray path = QFile::encodeName(source.toLocalFile());
        const GObjectPtr<GFile> file(g_file_new_for_path(path.constData()));
        return openStream(file.get(), gio).stream;
    }

    const QByteArray uri = source.toEncoded(QUrl::FullyEncoded);
    const GObjectPtr<GFile> file(g_file_new_for_uri(uri.constData()));

    // The daemon's stream reuses the desktop mount, including mounts without a FUSE path.
    auto result = openStream(file.get(), gio);
    if (result.stream || gio.interrupted()) {
        return std::move(result.stream);
    }

    // A desktop mount may expose a seekable local FUSE path.
    const GObjectPtr<GMount> mount(g_file_find_enclosing_mount(file.get(), gio.handle(), nullptr));
    if (mount && !gio.interrupted()) {
        const std::unique_ptr<char, decltype(&g_free)> path(g_file_get_path(file.get()), &g_free);
        if (path) {
            const GObjectPtr<GFile> mountedFile(g_file_new_for_path(path.get()));
            return openStream(mountedFile.get(), gio).stream;
        }
    }

    if (result.notMounted && source.userName().isEmpty() && mountGuestShare(file.get(), gio)) {
        return openStream(file.get(), gio).stream;
    }
    return {};
}

QUrl resolveSmb(const QUrl &url)
{
    const QUrl normalized = MediaSource::normalizeSmbUrl(url);
    const bool preferKioFuse = prefersKioFuse();
    if (preferKioFuse) {
        if (const QUrl mounted = resolveWithKioFuse(normalized); !mounted.isEmpty()) {
            return mounted;
        }
    }

    const QByteArray uri = normalized.toEncoded(QUrl::FullyEncoded);
    const GObjectPtr<GFile> file(g_file_new_for_uri(uri.constData()));
    const std::unique_ptr<char, decltype(&g_free)> path(g_file_get_path(file.get()), &g_free);
    if (path) {
        return QUrl::fromLocalFile(QFile::decodeName(path.get()));
    }
    if (!preferKioFuse) {
        if (const QUrl mounted = resolveWithKioFuse(normalized); !mounted.isEmpty()) {
            return mounted;
        }
    }
    return url;
}

bool isAbsoluteLocalPath(const QString &path)
{
    return path.startsWith(u'/');
}

QUrl localOrOtherUrlFromInput(const QString &input)
{
    return QUrl::fromUserInput(input, QDir::currentPath(), QUrl::AssumeLocalFile);
}

QByteArray mpvFilename(const QString &path)
{
    return QFile::encodeName(path);
}
}
