#include "../Desktop.h"

#include <QGuiApplication>

namespace Velune::Desktop {

void prepareApplication()
{
    // Qt uses the executable's Windows shell identity by default.
}

std::optional<NativeVideoConfig> nativeVideoConfig()
{
    if (QGuiApplication::platformName() != QStringLiteral("windows"))
        return std::nullopt;
    if (qEnvironmentVariable("VELUNE_NATIVE_VULKAN") == QStringLiteral("1"))
        return NativeVideoConfig{"winvk", "vulkan", true};
    return NativeVideoConfig{"d3d11", "d3d11"};
}

}
