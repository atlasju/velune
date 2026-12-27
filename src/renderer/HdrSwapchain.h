#pragma once

class QQuickWindow;

namespace HdrSwapchain {

// Configure on the GUI thread after installing the Vulkan instance and before showing the window.
void request(QQuickWindow *window, int physicalDeviceIndex);

// Inspect the swapchain from the scene graph render thread.
bool isActive(QQuickWindow *window);

}
