#pragma once

#include <optional>

namespace Velune::Desktop {

struct NativeVideoConfig {
    const char *gpuContext;
    const char *gpuApi = nullptr;
    bool experimentalVulkan = false;
};

void prepareApplication();
std::optional<NativeVideoConfig> nativeVideoConfig();

}
