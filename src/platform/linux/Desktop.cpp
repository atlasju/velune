#include "../Desktop.h"

#include <QGuiApplication>
#include <QStandardPaths>

namespace Velune::Desktop {

void prepareApplication()
{
    const QString desktopId = QStringLiteral("velune");
    // Portal registration needs an installed desktop entry before Qt requests settings.
    if (!QStandardPaths::locate(QStandardPaths::ApplicationsLocation, desktopId + QStringLiteral(".desktop")).isEmpty()) {
        QGuiApplication::setDesktopFileName(desktopId);
    }
}

std::optional<NativeVideoConfig> nativeVideoConfig()
{
    const QString platform = QGuiApplication::platformName();
    const bool vulkan = qEnvironmentVariable("VELUNE_NATIVE_VULKAN") == QStringLiteral("1");
    if (platform.startsWith(QStringLiteral("wayland"))) {
        if (vulkan)
            return NativeVideoConfig{"waylandvk", "vulkan", true};
        return NativeVideoConfig{"waylandvk", "vulkan"};
    }
    if (platform == QStringLiteral("xcb") && vulkan)
        return NativeVideoConfig{"x11vk", "vulkan", true};
    return std::nullopt;
}

}
