#pragma once

#include <QtTypes>

#include <atomic>
#include <chrono>
#include <memory>

class QUrl;
class QByteArray;
class QString;

namespace MediaIO {
using Clock = std::chrono::steady_clock;

class Cancellation
{
public:
    explicit Cancellation(Clock::time_point deadline) : deadline(deadline) {}
    virtual ~Cancellation() = default;

    bool interrupted() const
    {
        return m_cancelled.load(std::memory_order_relaxed) || Clock::now() >= deadline;
    }

    void cancel()
    {
        m_cancelled.store(true, std::memory_order_relaxed);
        cancelIO();
    }

    const Clock::time_point deadline;

private:
    virtual void cancelIO() = 0;

    std::atomic_bool m_cancelled{false};
};

enum class SeekFrom { Start, Current, End };

class Stream
{
public:
    virtual ~Stream() = default;

    // Read returns zero at EOF. Read and seek return -1 on failure.
    virtual qint64 read(char *bytes, qint64 count) = 0;
    virtual qint64 seek(qint64 offset, SeekFrom from) = 0;
    virtual qint64 size() const = 0;
};

std::unique_ptr<Cancellation> makeCancellation(Clock::time_point deadline);
// The stream is used on the worker thread and must be destroyed before cancellation.
std::unique_ptr<Stream> openPreview(const QUrl &source, const Cancellation &cancellation);
bool isAbsoluteLocalPath(const QString &path);
QUrl localOrOtherUrlFromInput(const QString &input);
QByteArray mpvFilename(const QString &path);
QUrl resolveSmb(const QUrl &url);
}
