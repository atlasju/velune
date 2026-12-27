#pragma once

#include "platform/NativeDisplay.h"

#include <functional>
#include <memory>

struct mpv_handle;

struct VideoSurface
{
    std::shared_ptr<mpv_handle> playback;
    Platform::NativeDisplay display;

    // Frame requests can arrive on an mpv thread. Initialization and
    // teardown callbacks run on the render thread.
    std::function<void()> requestFrame;
    std::function<void(int)> initialized;
    std::function<void()> invalidated;
    std::function<void(bool)> outputChanged;
};
