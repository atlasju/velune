#include "platform/NativeDisplay.h"

#include <QGuiApplication>

Platform::NativeDisplay Platform::nativeDisplay()
{
#ifdef QT_FEATURE_xcb
#if QT_CONFIG(xcb)
    if (auto *x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>()) {
        return {NativeDisplay::Type::X11, x11->display()};
    }
#endif
#endif
#ifdef QT_FEATURE_wayland
#if QT_CONFIG(wayland)
    if (auto *wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>()) {
        return {NativeDisplay::Type::Wayland, wayland->display()};
    }
#endif
#endif
    return {};
}
