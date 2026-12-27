#include "ExtraControls.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <mpv/client.h>

namespace {

// Keep ExtraControls replies separate from VideoItem's option and setting replies.
constexpr quint64 FrameStepRequest = quint64{1} << 61;
constexpr quint64 LoopSeekRequest = FrameStepRequest | (quint64{1} << 60);

QString errorText(int error)
{
    return QString::fromUtf8(mpv_error_string(error));
}

}

ExtraControls::ExtraControls(QObject *parent) : QObject(parent) {}

void ExtraControls::attach(mpv_handle *handle)
{
    if (m_handle == handle) {
        return;
    }
    m_handle = handle;
    m_pendingScreenshots.clear();
    reset();
}

void ExtraControls::reset()
{
    if (m_loopA < 0 && m_loopB < 0) {
        return;
    }
    if (m_handle) {
        clearLoop();
    } else {
        m_loopA = m_loopB = -1;
        emit loopChanged();
    }
}

void ExtraControls::toggleAB(double position)
{
    if (!m_handle) {
        return;
    }
    if (m_loopB >= 0) {
        clearAB();
        return;
    }
    if (!std::isfinite(position) || position < 0) {
        return;
    }
    if (m_loopA >= 0 && std::abs(position - m_loopA) < 0.000001) {
        emit message(tr("Choose a different time for the second loop point."));
        return;
    }

    double start = m_loopA < 0 ? position : std::min(m_loopA, position);
    double end = m_loopA < 0 ? -1 : std::max(m_loopA, position);
    int result = mpv_set_property(m_handle, "ab-loop-a", MPV_FORMAT_DOUBLE, &start);
    if (result >= 0 && end >= 0) {
        result = mpv_set_property(m_handle, "ab-loop-b", MPV_FORMAT_DOUBLE, &end);
        if (result < 0 && start != m_loopA) {
            mpv_set_property(m_handle, "ab-loop-a", MPV_FORMAT_DOUBLE, &m_loopA);
        }
    }
    if (result < 0) {
        emit message(tr("Could not set a loop point (%1).").arg(errorText(result)));
        return;
    }
    m_loopA = start;
    m_loopB = end;
    emit loopChanged();

    if (end >= 0) {
        // The core may already be past the B time reported by the UI. Start
        // inside the loop so it takes effect even in that case.
        const QByteArray time = QByteArray::number(start, 'f', 6);
        const char *arguments[] = {"seek", time.constData(), "absolute+exact", nullptr};
        const int seekResult = mpv_command_async(m_handle, LoopSeekRequest, arguments);
        if (seekResult < 0) {
            handleReply(LoopSeekRequest, seekResult);
        }
    }
}

void ExtraControls::clearAB()
{
    if (!m_handle || (m_loopA < 0 && m_loopB < 0)) {
        return;
    }
    const int result = clearLoop();
    if (result < 0) {
        emit message(tr("Could not clear the loop points (%1).").arg(errorText(result)));
    }
}

int ExtraControls::clearLoop()
{
    const int endResult = mpv_set_property_string(m_handle, "ab-loop-b", "no");
    const int startResult = mpv_set_property_string(m_handle, "ab-loop-a", "no");
    const double start = startResult >= 0 ? -1 : m_loopA;
    const double end = endResult >= 0 ? -1 : m_loopB;
    if (start != m_loopA || end != m_loopB) {
        m_loopA = start;
        m_loopB = end;
        emit loopChanged();
    }
    return std::min(endResult, startResult);
}

bool ExtraControls::hasVideo() const
{
    int64_t width = 0;
    return m_handle && mpv_get_property(m_handle, "width", MPV_FORMAT_INT64, &width) >= 0
        && width > 0;
}

void ExtraControls::screenshot()
{
    if (!hasVideo()) {
        emit message(tr("A video frame is required to take a screenshot."));
        return;
    }
    const QString pictures = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (pictures.isEmpty() || !QDir().mkpath(pictures)) {
        emit message(tr("Could not open the Pictures folder."));
        return;
    }

    const QString name = QStringLiteral("Velune-%1-%2.png").arg(
        QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")),
        QUuid::createUuid().toString(QUuid::Id128).left(8));
    const QString path = QDir(pictures).filePath(name);
    const QByteArray utf8Path = path.toUtf8();
    const char *arguments[] = {"screenshot-to-file", utf8Path.constData(), "subtitles", nullptr};
    const quint64 request = FrameStepRequest | ++m_nextScreenshot;
    const int result = mpv_command_async(m_handle, request, arguments);
    if (result < 0) {
        emit message(tr("Could not capture a screenshot (%1).").arg(errorText(result)));
        return;
    }
    m_pendingScreenshots.insert(request, path);
}

void ExtraControls::stepFrame(bool backwards)
{
    if (!hasVideo()) {
        emit message(tr("A video track is required to step frames."));
        return;
    }
    const char *arguments[] = {backwards ? "frame-back-step" : "frame-step", nullptr};
    const int result = mpv_command_async(m_handle, FrameStepRequest, arguments);
    if (result < 0) {
        handleReply(FrameStepRequest, result);
    }
}

bool ExtraControls::handleReply(quint64 request, int error)
{
    if (request == LoopSeekRequest) {
        if (error < 0) {
            emit message(tr("Could not seek to the first loop point (%1).").arg(errorText(error)));
        }
        return true;
    }
    if (request == FrameStepRequest) {
        if (error < 0) {
            emit message(tr("Could not step frames (%1).").arg(errorText(error)));
        }
        return true;
    }
    const QString path = m_pendingScreenshots.take(request);
    if (path.isEmpty()) {
        return false;
    }
    if (error < 0) {
        QFile::remove(path);
        emit message(tr("Could not capture a screenshot (%1).").arg(errorText(error)));
    } else {
        emit message(tr("Screenshot saved to %1.").arg(QDir::toNativeSeparators(path)));
    }
    return true;
}

QVariantMap ExtraControls::info() const
{
    QVariantMap values;
    if (!m_handle) {
        return values;
    }
    const auto readText = [&](const char *property, const QString &key) {
        char *text = mpv_get_property_string(m_handle, property);
        if (text) {
            values.insert(key, QString::fromUtf8(text));
            mpv_free(text);
        }
    };
    const auto readNumber = [&](const char *property, const QString &key) {
        double value = 0;
        if (mpv_get_property(m_handle, property, MPV_FORMAT_DOUBLE, &value) >= 0
            && std::isfinite(value) && value > 0) {
            values.insert(key, value);
        }
    };
    readText("current-tracks/video/codec", QStringLiteral("videoCodec"));
    readText("current-tracks/audio/codec", QStringLiteral("audioCodec"));
    readText("hwdec-current", QStringLiteral("hwdec"));
    readNumber("width", QStringLiteral("width"));
    readNumber("height", QStringLiteral("height"));
    readNumber("video-bitrate", QStringLiteral("videoBitrate"));
    readNumber("audio-bitrate", QStringLiteral("audioBitrate"));
    const QString fps = QStringLiteral("fps");
    readNumber("container-fps", fps);
    if (!values.contains(fps)) {
        readNumber("estimated-vf-fps", fps);
    }
    return values;
}
