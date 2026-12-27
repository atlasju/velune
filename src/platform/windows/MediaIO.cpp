#include "platform/MediaIO.h"
#include "playback/MediaSource.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <qt_windows.h>

#include <limits>
#include <mutex>

namespace MediaIO {
namespace {
class FileCancellation final : public Cancellation
{
public:
    using Cancellation::Cancellation;

    class Operation
    {
    public:
        explicit Operation(const FileCancellation &cancellation) : m_cancellation(cancellation)
        {
            const std::lock_guard lock(m_cancellation.m_mutex);
            if (!m_cancellation.interrupted()) {
                DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(),
                    &m_cancellation.m_worker, 0, FALSE, DUPLICATE_SAME_ACCESS);
            }
        }

        ~Operation()
        {
            const std::lock_guard lock(m_cancellation.m_mutex);
            if (m_cancellation.m_worker) {
                CloseHandle(m_cancellation.m_worker);
                m_cancellation.m_worker = nullptr;
            }
        }

        Operation(const Operation &) = delete;
        Operation &operator=(const Operation &) = delete;

    private:
        const FileCancellation &m_cancellation;
    };

private:
    void cancelIO() override
    {
        const std::lock_guard lock(m_mutex);
        if (m_worker) {
            // Try to interrupt a blocking network file operation in Qt's worker.
            CancelSynchronousIo(m_worker);
        }
    }

    mutable std::mutex m_mutex;
    mutable HANDLE m_worker = nullptr;
};

class FileStream final : public Stream
{
public:
    FileStream(const QString &path, const FileCancellation &cancellation)
        : m_file(path), m_cancellation(cancellation)
    {
    }

    bool open()
    {
        const FileCancellation::Operation operation(m_cancellation);
        if (m_cancellation.interrupted() || !QFileInfo(m_file.fileName()).isFile()
            || m_cancellation.interrupted() || !m_file.open(QIODevice::ReadOnly)) {
            return false;
        }
        if (m_cancellation.interrupted() || m_file.isSequential()) {
            return false;
        }
        m_size = m_file.size();
        return !m_cancellation.interrupted();
    }

    qint64 read(char *bytes, qint64 count) override
    {
        const FileCancellation::Operation operation(m_cancellation);
        return m_cancellation.interrupted() ? -1 : m_file.read(bytes, count);
    }

    qint64 seek(qint64 offset, SeekFrom from) override
    {
        const FileCancellation::Operation operation(m_cancellation);
        if (m_cancellation.interrupted()) {
            return -1;
        }
        const qint64 base = from == SeekFrom::Start ? 0 : from == SeekFrom::Current ? m_file.pos() : m_size;
        if (base < 0 || offset < -base || offset > std::numeric_limits<qint64>::max() - base) {
            return -1;
        }
        const qint64 position = base + offset;
        return m_file.seek(position) ? position : -1;
    }

    qint64 size() const override { return m_size; }

private:
    QFile m_file;
    const FileCancellation &m_cancellation;
    qint64 m_size = -1;
};
}

std::unique_ptr<Cancellation> makeCancellation(Clock::time_point deadline)
{
    return std::make_unique<FileCancellation>(deadline);
}

std::unique_ptr<Stream> openPreview(const QUrl &source, const Cancellation &cancellation)
{
    const QString path = source.isLocalFile() ? source.toLocalFile() : MediaSource::windowsUncPath(source);
    if (!isAbsoluteLocalPath(path) || cancellation.interrupted()) {
        return {};
    }
    auto stream = std::make_unique<FileStream>(path, static_cast<const FileCancellation &>(cancellation));
    if (!stream->open()) {
        return {};
    }
    return stream;
}

QUrl resolveSmb(const QUrl &url)
{
    const QString path = MediaSource::windowsUncPath(url);
    return path.isEmpty() ? QUrl{} : QUrl::fromLocalFile(path);
}

bool isAbsoluteLocalPath(const QString &path)
{
    const QString normalized = QDir::fromNativeSeparators(path);
    if (normalized.startsWith(u'/')) {
        return true;
    }
    if (normalized.size() < 3 || normalized.at(1) != u':' || normalized.at(2) != u'/') {
        return false;
    }
    const auto drive = normalized.front();
    return (drive >= u'A' && drive <= u'Z') || (drive >= u'a' && drive <= u'z');
}

QUrl localOrOtherUrlFromInput(const QString &input)
{
    if (isAbsoluteLocalPath(input)) {
        return QUrl::fromLocalFile(QDir::fromNativeSeparators(input));
    }
    return QUrl::fromUserInput(input, QDir::currentPath(), QUrl::AssumeLocalFile);
}

QByteArray mpvFilename(const QString &path)
{
    return QDir::toNativeSeparators(path).toUtf8();
}
}
