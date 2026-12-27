#pragma once

namespace Platform {
struct NativeDisplay
{
    enum class Type { Unavailable, X11, Wayland };

    Type type = Type::Unavailable;
    void *handle = nullptr;
};

// Call on the GUI thread. The connection belongs to Qt.
NativeDisplay nativeDisplay();
}
