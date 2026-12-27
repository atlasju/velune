#include "VulkanMailbox.h"
#include "VulkanVideoItem.h"
#include "HdrSwapchain.h"
#include <velune_output.h>

#include <QQuickGraphicsConfiguration>
#include <QQuickWindow>
#include <QSGSimpleTextureNode>
#include <QSGTexture>
#include <QUuid>
#include <QVulkanInstance>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <utility>
#include <vector>

namespace {
QVulkanInstance *activeInstance = nullptr;
int deviceIndex = -1;
QByteArray deviceId;
QByteArrayList deviceExtensions;
}

VulkanSetup::VulkanSetup() = default;
VulkanSetup::~VulkanSetup()
{
    if (activeInstance == m_instance.get())
        activeInstance = nullptr;
}

bool VulkanSetup::enable()
{
    auto instance = std::make_unique<QVulkanInstance>();
    instance->setApiVersion(QVersionNumber(1, 2));
    auto extensions = QQuickGraphicsConfiguration::preferredInstanceExtensions();
    if (!extensions.contains(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME) && instance->supportedExtensions().contains(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME))
        extensions.append(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
    instance->setExtensions(extensions);
    if (!instance->create())
        return false;

    // Use the same physical adapter for Qt and the independent gpu-next device.
    uint32_t count = 0;
    auto vk = instance->vkInstance();
    if (vkEnumeratePhysicalDevices(vk, &count, nullptr) != VK_SUCCESS || !count)
        return false;
    std::vector<VkPhysicalDevice> gpus(count);
    if (vkEnumeratePhysicalDevices(vk, &count, gpus.data()) != VK_SUCCESS)
        return false;
    bool forced = false;
    const int requested = qEnvironmentVariableIntValue("QT_VK_PHYSICAL_DEVICE_INDEX", &forced);
    for (uint32_t i = 0; i < count; ++i) {
        if (forced && int(i) != requested)
            continue;
        VkPhysicalDeviceIDProperties id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
        VkPhysicalDeviceProperties2 info{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &id};
        vkGetPhysicalDeviceProperties2(gpus[i], &info);
        if (info.properties.apiVersion < VK_API_VERSION_1_2)
            continue;
        uint32_t n = 0;
        if (vkEnumerateDeviceExtensionProperties(gpus[i], nullptr, &n, nullptr) != VK_SUCCESS)
            continue;
        std::vector<VkExtensionProperties> list(n);
        if (vkEnumerateDeviceExtensionProperties(gpus[i], nullptr, &n, list.data()) != VK_SUCCESS)
            continue;
        const auto has = [&](const char *name) {
            return std::any_of(list.begin(), list.end(), [name](const auto &e) {
                return !qstrcmp(e.extensionName, name);
            });
        };
        if (!has(VK_KHR_SWAPCHAIN_EXTENSION_NAME))
            continue;
        deviceExtensions.clear();
        if (has(VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME) && has(VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME))
            deviceExtensions = {VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME, VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME};
        deviceIndex = int(i);
        deviceId = QUuid::fromRfc4122(QByteArray(reinterpret_cast<const char *>(id.deviceUUID), VK_UUID_SIZE))
            .toByteArray(QUuid::WithoutBraces);
        qputenv("QT_VK_PHYSICAL_DEVICE_INDEX", QByteArray::number(i));
        m_instance = std::move(instance);
        activeInstance = m_instance.get();
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
        return true;
    }
    return false;
}

struct VulkanOutput::State {
    velune_output callbacks{};
    VulkanMailbox mailbox;
    std::function<void()> request;
    std::mutex lock;
    QSize size;
    void *vo = nullptr;
    void (*wake)(void *) = nullptr;
    std::atomic_bool hdr = false;
    std::atomic_bool sharing = false;
    QImage copy;
    // The following fields belong exclusively to the mpv VO thread.
    pl_gpu gpu = nullptr;
    pl_tex staging = nullptr;
    bool shared = false;
    bool pq = false;
    bool logged = false;

    void resize(QSize value)
    {
        std::scoped_lock guard(lock);
        if (value == size)
            return;
        size = value;
        if (wake)
            wake(vo);
    }

    bool begin(pl_vulkan producer, QSize extent, pl_swapchain_frame *frame)
    {
        *frame = {};
        gpu = producer->gpu;
        pq = hdr;
        if (sharing) {
            auto target = mailbox.beginFrame(producer, extent,
                pq ? VK_FORMAT_A2B10G10R10_UNORM_PACK32 : VK_FORMAT_R8G8B8A8_UNORM);
            if (target.status == VulkanMailbox::Target::Status::Busy)
                return false;
            frame->fbo = target.texture;
            if (!target.texture)
                sharing = false;
        }
        shared = frame->fbo != nullptr;
        if (!logged) {
            qInfo("Velune gpu-next Vulkan: %s, %s", shared ? "GPU sharing" : "staging",
                  pq ? "BT.2020 PQ" : "sRGB");
            logged = true;
        }
        if (!shared) {
            // Drivers without cross-device semaphore support still use the
            // same gpu-next color pipeline. Preserve HDR precision on upload.
            pl_tex_params params{};
            params.w = extent.width();
            params.h = extent.height();
            params.format = pl_find_named_fmt(gpu, pq ? "rgba16f" : "rgba8");
            params.renderable = params.blit_dst = params.host_readable = true;
            if (!params.format || !pl_tex_recreate(gpu, &staging, &params))
                return false;
            frame->fbo = staging;
        }
        frame->color_space = pq ? pl_color_space_hdr10 : pl_color_space_srgb;
        frame->color_repr = pl_color_repr_rgb;
        frame->color_repr.alpha = PL_ALPHA_NONE;
        frame->color_repr.bits.sample_depth = frame->color_repr.bits.color_depth = pq ? 10 : 8;
        return true;
    }

    bool present()
    {
        if (shared) {
            if (!mailbox.submitFrame()) {
                sharing = false;
                return false;
            }
        } else {
            QImage image(staging->params.w, staging->params.h,
                         pq ? QImage::Format_RGBA16FPx4 : QImage::Format_RGBA8888);
            if (image.isNull())
                return false;
            pl_tex_transfer_params params{};
            params.tex = staging;
            params.ptr = image.bits();
            params.row_pitch = image.bytesPerLine();
            if (!pl_tex_download(gpu, &params))
                return false;
            std::scoped_lock guard(lock);
            copy = std::move(image);
        }
        request();
        return true;
    }

    void reset()
    {
        mailbox.resetProducer();
        if (staging)
            pl_tex_destroy(gpu, &staging);
        gpu = nullptr;
        logged = false;
    }
};

VulkanOutput::VulkanOutput() : state(std::make_unique<State>()) {}
VulkanOutput::~VulkanOutput() = default;

int VulkanOutput::configure(mpv_handle *player, std::function<void()> update)
{
    state->request = std::move(update);
    const auto display = Platform::nativeDisplay();
    using Type = Platform::NativeDisplay::Type;
    state->callbacks = {
        state.get(), display.type == Type::Wayland ? "wl" : display.type == Type::X11 ? "x11" : nullptr,
        display.handle,
        [](void *p, void *vo, void (*wake)(void *)) {
            auto &s = *static_cast<State *>(p);
            std::scoped_lock guard(s.lock);
            s.vo = vo;
            s.wake = wake;
        },
        [](void *p, int *w, int *h) {
            auto &s = *static_cast<State *>(p);
            std::scoped_lock guard(s.lock);
            *w = std::max(1, s.size.width());
            *h = std::max(1, s.size.height());
        },
        [](void *p, pl_vulkan vk, int w, int h, pl_swapchain_frame *frame) {
            return static_cast<State *>(p)->begin(vk, QSize(w, h), frame);
        },
        [](void *p) { return static_cast<State *>(p)->present(); },
        [](void *p) { static_cast<State *>(p)->reset(); }
    };
    velune_set_output(player, &state->callbacks);
    const char *options[][2] = {
        {"vo", "gpu-next"}, {"gpu-api", "vulkan"}, {"gpu-context", "velune"},
        {"gpu-sw", "yes"}, {"vulkan-device", deviceId.constData()},
        {"vulkan-async-compute", "no"}, {"vulkan-async-transfer", "no"},
        {"target-colorspace-hint", "no"}, {"target-prim", "auto"}, {"target-trc", "auto"}
    };
    for (const auto &option : options) {
        const int rc = mpv_set_option_string(player, option[0], option[1]);
        if (rc < 0) {
            qWarning("Vulkan option %s failed: %s", option[0], mpv_error_string(rc));
            return rc;
        }
    }
    return 0;
}

namespace {
class VideoNode final : public QSGNode
{
public:
    VideoNode(VideoSurface surface, VulkanOutput::State &state, QQuickWindow *window)
        : surface(std::move(surface)), state(state)
    {
        state.hdr = HdrSwapchain::isActive(window);
        state.sharing = !deviceExtensions.isEmpty() && !qEnvironmentVariableIsSet("VELUNE_VULKAN_STAGING")
            && state.mailbox.attachConsumer(window);
        this->surface.outputChanged(state.hdr.load());
    }
    ~VideoNode() override
    {
        surface.invalidated();
        if (node) {
            removeChildNode(node);
            delete node;
        }
        state.sharing = false;
        state.mailbox.resetConsumer();
    }

    void update(QQuickWindow *window, QRectF rect)
    {
        const auto size = (rect.size() * window->effectiveDevicePixelRatio()).toSize();
        if (size.isEmpty())
            return;
        state.resize(size);
        if (!ready) {
            ready = true;
            surface.initialized(0);
        }
        QSGTexture *texture = nullptr;
        if (state.sharing) {
            texture = state.mailbox.updateTexture();
            if (state.mailbox.consumerFailed())
                state.sharing = false;
        }
        bool ownsUpload = false;
        if (!state.sharing) {
            QImage copy;
            {
                std::scoped_lock guard(state.lock);
                copy = std::exchange(state.copy, {});
            }
            if (!copy.isNull()) {
                texture = window->createTextureFromImage(copy, QQuickWindow::TextureIsOpaque);
                ownsUpload = true;
            }
        }
        if (texture) {
            if (!node) {
                node = new QSGSimpleTextureNode;
                node->setFiltering(QSGTexture::Linear);
                appendChildNode(node);
            }
            node->setTexture(texture);
            if (ownsUpload)
                uploaded.reset(texture);
            node->markDirty(QSGNode::DirtyMaterial);
        }
        if (node)
            node->setRect(rect);
    }

private:
    VideoSurface surface;
    VulkanOutput::State &state;
    std::unique_ptr<QSGTexture> uploaded;
    QSGSimpleTextureNode *node = nullptr;
    bool ready = false;
};
}

VulkanVideoItem::VulkanVideoItem(VideoSurface surface, VulkanOutput *output, QQuickItem *parent)
    : QQuickItem(parent), m_surface(std::move(surface)), m_output(output)
{
    if (!m_output)
        return;
    setFlag(ItemHasContents);
    const auto configure = [](QQuickWindow *window) {
        if (!window || !activeInstance)
            return;
        window->setVulkanInstance(activeInstance);
        auto config = window->graphicsConfiguration();
        config.setDeviceExtensions(deviceExtensions);
        window->setGraphicsConfiguration(config);
        HdrSwapchain::request(window, deviceIndex);
    };
    configure(window());
    connect(this, &QQuickItem::windowChanged, this, configure);
}

QSGNode *VulkanVideoItem::updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *)
{
    auto *node = static_cast<VideoNode *>(oldNode);
    if (!node)
        node = new VideoNode(m_surface, *m_output->state, window());
    node->update(window(), boundingRect());
    return node;
}
