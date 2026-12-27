#include "HdrOutput.h"
#include "../platform/Desktop.h"

#include <mpv/client.h>

namespace {
QByteArray propertyText(mpv_handle *handle, const char *name)
{
    char *value = mpv_get_property_string(handle, name);
    QByteArray text(value);
    mpv_free(value);
    return text;
}
}

HdrOutput::HdrOutput(QObject *parent) : QObject(parent)
{
    timer.setInterval(150);
    connect(&timer, &QTimer::timeout, this, &HdrOutput::poll);
}

HdrOutput::~HdrOutput()
{
    reset();
}

bool HdrOutput::available() const
{
    return Velune::Desktop::nativeVideoConfig().has_value();
}

bool HdrOutput::experimentalVulkan() const
{
    const auto config = Velune::Desktop::nativeVideoConfig();
    return config && config->experimentalVulkan;
}

void HdrOutput::open()
{
    if (!embedded || active())
        return;
    const auto nativeConfig = Velune::Desktop::nativeVideoConfig();
    if (!nativeConfig) {
        emit message(tr("Cannot open the native video output."));
        return;
    }
    const auto path = propertyText(embedded, "path");
    if (path.isEmpty())
        return;
    output = mpv_create();
    if (!output) {
        emit message(tr("Cannot open the native video output."));
        return;
    }
    const char *options[][2] = {
        {"config", "no"}, {"load-scripts", "no"}, {"terminal", "no"},
        {"vo", "gpu-next"}, {"gpu-sw", "yes"},
        {"gpu-context", nativeConfig->gpuContext}, {"gpu-api", nativeConfig->gpuApi},
        {"target-colorspace-hint", "auto"}, {"target-colorspace-hint-mode", "target"},
        {"input-default-bindings", "yes"}, {"input-vo-keyboard", "yes"},
        {"sub-auto", "no"}, {"osc", "yes"}, {"fullscreen", "yes"}, {"title", "Velune"},
        {"idle", "yes"}, {"keep-open", "yes"}, {"pause", "yes"}
    };
    for (const auto &option : options) {
        if (option[1] && mpv_set_option_string(output, option[0], option[1]) < 0) {
            reset();
            emit message(tr("Cannot open the native video output."));
            return;
        }
    }
    for (const char *name : {"hwdec", "tone-mapping", "volume", "speed", "audio-delay",
                             "sub-font", "sub-font-size", "sub-bold", "sub-italic", "sub-spacing",
                             "sub-blur", "sub-color", "sub-outline-color", "sub-outline-size",
                             "sub-back-color", "sub-shadow-offset", "sub-ass-override",
                             "sub-ass-style-overrides", "sub-delay", "sub-visibility", "video-rotate"}) {
        const auto value = propertyText(embedded, name);
        if (!value.isEmpty())
            mpv_set_option_string(output, name, value.constData());
    }
    position = 0;
    mpv_get_property(embedded, "time-pos", MPV_FORMAT_DOUBLE, &position);
    const auto start = QByteArray::number(position, 'f', 3);
    mpv_set_option_string(output, "start", start.constData());
    const char *load[] = {"loadfile", path.constData(), nullptr};
    if (mpv_initialize(output) < 0 || mpv_command_async(output, 1, load) < 0) {
        reset();
        emit message(tr("Cannot open the native video output."));
        return;
    }
    embeddedPaused = paused = propertyText(embedded, "pause") == "yes";
    mpv_set_property_string(embedded, "pause", "yes");
    timer.start();
    emit changed();
}

void HdrOutput::syncTracks()
{
    if (!output || !started || !embedded)
        return;
    // External track numbers differ between the two mpv instances. Mirror
    // the selected file, including a sidecar discovered after the window opened.
    const auto mirror = [this](const char *property, const char *externalName,
                               const char *command, QByteArray &last) {
        const auto id = propertyText(embedded, property);
        const auto file = propertyText(embedded, externalName);
        const auto selection = file.isEmpty() ? id : file;
        if (selection.isEmpty() || selection == last)
            return;
        last = selection;
        if (!file.isEmpty()) {
            const char *args[] = {command, file.constData(), "select", nullptr};
            mpv_command_async(output, 0, args);
        } else {
            const char *args[] = {"set", property, id.constData(), nullptr};
            mpv_command_async(output, 0, args);
        }
    };
    mirror("aid", "current-tracks/audio/external-filename", "audio-add", audioSelection);
    mirror("sid", "current-tracks/sub/external-filename", "sub-add", subtitleSelection);
}

void HdrOutput::poll()
{
    while (output) {
        const auto *event = mpv_wait_event(output, 0);
        switch (event->event_id) {
        case MPV_EVENT_NONE: {
            if (!started)
                return;
            double value;
            if (mpv_get_property(output, "time-pos", MPV_FORMAT_DOUBLE, &value) >= 0)
                position = value;
            const auto pause = propertyText(output, "pause");
            if (!pause.isEmpty() && (pause == "yes") != paused) {
                paused = pause == "yes";
                emit changed();
            }
            const auto gamma = QString::fromUtf8(propertyText(output, "video-target-params/gamma"));
            if (target != gamma) {
                target = gamma;
                emit changed();
            }
            return;
        }
        case MPV_EVENT_FILE_LOADED:
            if (propertyText(output, "current-vo") != "gpu-next") {
                finish(true);
                return;
            }
            started = true;
            emit changed();
            syncTracks();
            mpv_set_property_string(output, "pause", paused ? "yes" : "no");
            break;
        case MPV_EVENT_END_FILE:
            finish(static_cast<mpv_event_end_file *>(event->data)->reason == MPV_END_FILE_REASON_ERROR);
            return;
        case MPV_EVENT_SHUTDOWN:
            finish(!started);
            return;
        case MPV_EVENT_COMMAND_REPLY:
            if (event->reply_userdata == 1 && event->error < 0) {
                finish(true);
                return;
            }
            break;
        default: break;
        }
    }
}

void HdrOutput::reset()
{
    if (!output)
        return;
    timer.stop();
    mpv_terminate_destroy(output);
    output = nullptr;
    started = false;
    target.clear();
    audioSelection.clear();
    subtitleSelection.clear();
    emit changed();
}

void HdrOutput::finish(bool failed)
{
    const bool resumePosition = started && !failed;
    reset();
    if (embedded) {
        if (resumePosition)
            mpv_set_property_async(embedded, 0, "time-pos", MPV_FORMAT_DOUBLE, &position);
        const bool resumePaused = failed ? embeddedPaused : paused;
        mpv_set_property_string(embedded, "pause", resumePaused ? "yes" : "no");
    }
    if (failed)
        emit message(tr("Cannot open the native video output."));
}

void HdrOutput::close()
{
    if (active())
        finish(false);
}
