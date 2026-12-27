#include "HdrSwapchain.h"

#include <QColorSpace>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QSurfaceFormat>
#include <QVulkanFunctions>
#include <QVulkanInstance>
#include <rhi/qrhi.h>

#include <vulkan/vulkan.h>

#include <algorithm>
#include <vector>

namespace {
#if QT_VERSION >= QT_VERSION_CHECK(6, 11, 0)
std::vector<VkSurfaceFormatKHR> surfaceFormats(QWindow &probe, int physicalDeviceIndex)
{
    QVulkanInstance *instance = probe.vulkanInstance();
    auto *functions = instance->functions();
    uint32_t deviceCount = 0;
    if (functions->vkEnumeratePhysicalDevices(instance->vkInstance(), &deviceCount, nullptr) != VK_SUCCESS
        || physicalDeviceIndex < 0 || uint32_t(physicalDeviceIndex) >= deviceCount)
        return {};

    std::vector<VkPhysicalDevice> devices(deviceCount);
    if (functions->vkEnumeratePhysicalDevices(instance->vkInstance(), &deviceCount, devices.data()) != VK_SUCCESS)
        return {};

    const auto surface = QVulkanInstance::surfaceForWindow(&probe);
    const auto getFormats = reinterpret_cast<PFN_vkGetPhysicalDeviceSurfaceFormatsKHR>(
        instance->getInstanceProcAddr("vkGetPhysicalDeviceSurfaceFormatsKHR"));
    if (!surface || !getFormats)
        return {};

    const VkPhysicalDevice device = devices[physicalDeviceIndex];
    uint32_t count = 0;
    if (getFormats(device, surface, &count, nullptr) != VK_SUCCESS || !count)
        return {};

    std::vector<VkSurfaceFormatKHR> formats(count);
    if (getFormats(device, surface, &count, formats.data()) != VK_SUCCESS)
        return {};
    formats.resize(count);
    return formats;
}
#endif
}

void HdrSwapchain::request(QQuickWindow *window, [[maybe_unused]] int physicalDeviceIndex)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    if (qEnvironmentVariableIsSet("VELUNE_SDR") || !window || !window->vulkanInstance() || !QGuiApplication::platformName().startsWith(u"wayland"))
        return;

    // Qt's environment override takes precedence over the per-window request.
    const auto overrideFormat = qgetenv("QSG_RHI_HDR").toLower();
    if (!overrideFormat.isEmpty() && overrideFormat != QByteArrayLiteral("hdr10"))
        return;

#if QT_VERSION >= QT_VERSION_CHECK(6, 11, 0)
    auto *instance = window->vulkanInstance();
    if (!instance->extensions().contains(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME))
        return;

    // Recent Qt versions use PASS_THROUGH_EXT when the Vulkan driver advertises it.
    // In that case Qt supplies the Wayland image description from QSurfaceFormat.
    // Query a hidden surface first, since the main window format must be set before creation.
    const QColorSpace pq(QColorSpace::Bt2100Pq);
    QSurfaceFormat format = window->requestedFormat();
    format.setColorSpace(pq);
    QWindow probe(window->screen());
    probe.setSurfaceType(QWindow::VulkanSurface);
    probe.setVulkanInstance(instance);
    probe.setFormat(format);
    probe.create();

    const auto formats = surfaceFormats(probe, physicalDeviceIndex);
    const auto hdr = std::find_if(formats.begin(), formats.end(), [](const VkSurfaceFormatKHR &format) {
        return format.colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT
            && (format.format == VK_FORMAT_A2B10G10R10_UNORM_PACK32
#if QT_VERSION < QT_VERSION_CHECK(6, 12, 0)
                || format.format == VK_FORMAT_A2R10G10B10_UNORM_PACK32
#endif
            );
    });
    if (hdr == formats.end())
        return;

    const bool passThrough = std::any_of(formats.begin(), formats.end(), [hdr](const VkSurfaceFormatKHR &format) {
        return format.format == hdr->format && format.colorSpace == VK_COLOR_SPACE_PASS_THROUGH_EXT;
    });
    if (passThrough) {
        if (probe.format().colorSpace() != pq || (window->handle() && window->format().colorSpace() != pq))
            return;
        window->setFormat(format);
    }
#endif

    // Qt Quick checks HDR10 support on the real window before building its render pass and swapchain.
    window->setProperty("_qt_sg_hdr_format", QByteArrayLiteral("hdr10"));
#else
    Q_UNUSED(window);
#endif
}

bool HdrSwapchain::isActive(QQuickWindow *window)
{
    const auto *swapchain = window ? window->swapChain() : nullptr;
    return swapchain && !swapchain->currentPixelSize().isEmpty() && swapchain->format() == QRhiSwapChain::HDR10;
}
