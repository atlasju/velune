#include "renderer/VulkanMailbox.h"

#include <libplacebo/renderer.h>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QImage>
#include <QQuickGraphicsConfiguration>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSGSimpleTextureNode>
#include <QThread>
#include <QVulkanInstance>

#include <array>
#include <atomic>
#include <cstring>
#include <functional>

namespace {
constexpr std::array extensions{
    VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME,
    VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME
};

class MailboxNode final : public QSGNode
{
public:
    explicit MailboxNode(VulkanMailbox &mailbox) : mailbox(mailbox) {}

    ~MailboxNode() override
    {
        delete child;
        mailbox.resetConsumer();
    }

    void render(const QRectF &rect)
    {
        if (auto *texture = mailbox.updateTexture()) {
            if (!child) {
                child = new QSGSimpleTextureNode;
                appendChildNode(child);
            }
            child->setTexture(texture);
            child->setRect(rect);
        }
    }

private:
    VulkanMailbox &mailbox;
    QSGSimpleTextureNode *child = nullptr;
};

class MailboxItem final : public QQuickItem
{
public:
    MailboxItem(VulkanMailbox &mailbox, QQuickItem *parent) : QQuickItem(parent), mailbox(mailbox)
    {
        setFlag(ItemHasContents);
    }

    std::atomic<VkPhysicalDevice> physical = nullptr;
    std::atomic_bool unavailable = false;

private:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override
    {
        auto *node = static_cast<MailboxNode *>(old);
        if (!node) {
            if (!mailbox.attachConsumer(window())) {
                unavailable = true;
                return nullptr;
            }
            using R = QSGRendererInterface;
            auto *device = static_cast<const VkPhysicalDevice *>(
                window()->rendererInterface()->getResource(window(), R::PhysicalDeviceResource));
            physical = *device;
            node = new MailboxNode(mailbox);
        }
        node->render(boundingRect());
        return node;
    }

    VulkanMailbox &mailbox;
};

bool waitFor(const std::function<bool()> &condition)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition()) {
        if (timer.elapsed() >= 3000)
            return false;
        QCoreApplication::processEvents();
        QThread::msleep(10);
    }
    return true;
}

bool showColor(QQuickWindow &window, MailboxItem &item, const QColor &color)
{
    return waitFor([&] {
        item.update();
        const QImage image = window.grabWindow();
        return !image.isNull() && image.pixelColor(image.width() / 2, image.height() / 2) == color;
    });
}

struct Producer {
    VulkanMailbox &mailbox;
    pl_vulkan vk;
    pl_renderer renderer = nullptr;

    ~Producer() { reset(); }

    void reset()
    {
        pl_renderer_destroy(&renderer);
        mailbox.resetProducer();
        pl_vulkan_destroy(&vk);
    }

    bool render(QSize size, VkFormat format, const std::array<uint8_t, 4> &color)
    {
        if (!renderer)
            renderer = pl_renderer_create(nullptr, vk->gpu);
        if (!renderer)
            return false;

        struct pl_tex_params input{};
        input.w = input.h = 1;
        input.format = pl_find_named_fmt(vk->gpu, "rgba8");
        input.sampleable = true;
        input.initial_data = color.data();
        if (!input.format)
            return false;
        pl_tex source = pl_tex_create(vk->gpu, &input);
        if (!source)
            return false;

        const auto frame = mailbox.beginFrame(vk, size, format);
        if (frame.status != VulkanMailbox::Target::Status::Ready) {
            pl_tex_destroy(vk->gpu, &source);
            return false;
        }
        struct pl_frame image{};
        image.num_planes = 1;
        image.planes[0].texture = source;
        image.planes[0].components = 3;
        image.planes[0].component_mapping[0] = 0;
        image.planes[0].component_mapping[1] = 1;
        image.planes[0].component_mapping[2] = 2;
        image.repr = pl_color_repr_rgb;
        image.color = pl_color_space_srgb;
        auto target = image;
        target.planes[0].texture = frame.texture;
        const bool rendered = pl_render_image(renderer, &image, &target, &pl_render_fast_params);
        pl_tex_destroy(vk->gpu, &source);
        if (!rendered) {
            mailbox.cancelFrame();
            return false;
        }
        return mailbox.submitFrame();
    }

    bool send(QSize size, VkFormat format, const std::array<float, 4> &color)
    {
        const auto frame = mailbox.beginFrame(vk, size, format);
        if (frame.status != VulkanMailbox::Target::Status::Ready)
            return false;
        pl_tex_clear(vk->gpu, frame.texture, color.data());
        return mailbox.submitFrame();
    }
};

bool run(QQuickWindow &window, MailboxItem &item, Producer &producer)
{
    const QSize initial(192, 108);
    constexpr auto rgba8 = VK_FORMAT_R8G8B8A8_UNORM;
    constexpr auto rgb10 = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    constexpr auto rgba16f = VK_FORMAT_R16G16B16A16_SFLOAT;
    constexpr std::array<float, 4> red{1, 0, 0, 1};
    constexpr std::array<float, 4> green{0, 1, 0, 1};
    constexpr std::array<float, 4> blue{0, 0, 1, 1};

    if (!producer.send(initial, rgba8, red) || !producer.send(initial, rgba8, green)
        || !producer.send(initial, rgba8, blue))
        return false;
    const auto full = producer.mailbox.beginFrame(producer.vk, initial, rgba8);
    if (full.status == VulkanMailbox::Target::Status::Ready)
        producer.mailbox.cancelFrame();
    if (full.status != VulkanMailbox::Target::Status::Busy || !showColor(window, item, Qt::blue))
        return false;

    for (int frame = 0; frame < 6; ++frame) {
        const bool even = frame % 2 == 0;
        if (!producer.send(initial, rgba8, even ? red : green)
            || !showColor(window, item, even ? Qt::red : Qt::green))
            return false;
    }

    if (!producer.render({80, 48}, rgb10, {0, 0, 255, 255}) || !showColor(window, item, Qt::blue))
        return false;
    if (!producer.send({112, 64}, rgba16f, red) || !showColor(window, item, Qt::red))
        return false;
    if (!producer.send({112, 64}, rgba16f, green))
        return false;

    // Destroy the producer before Qt imports and displays its final frame.
    producer.reset();
    return showColor(window, item, Qt::green) && showColor(window, item, Qt::green);
}
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    VulkanMailbox mailbox;
    QVulkanInstance instance;
    instance.setApiVersion(QVersionNumber(1, 2));
    instance.setExtensions(QQuickGraphicsConfiguration::preferredInstanceExtensions());
    if (!instance.create()) {
        qWarning("No Vulkan instance is available");
        return 77;
    }

    QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
    QQuickWindow window;
    window.setVulkanInstance(&instance);
    QQuickGraphicsConfiguration config;
    config.setDeviceExtensions({extensions[0], extensions[1]});
    window.setGraphicsConfiguration(config);
    window.resize(192, 108);
    MailboxItem item(mailbox, window.contentItem());
    item.setSize(window.size());
    window.show();
    if (!waitFor([&] { return item.physical.load() || item.unavailable.load(); }) || item.unavailable) {
        qWarning("Qt Quick Vulkan OPAQUE_FD sharing is unavailable");
        return 77;
    }

    struct pl_vulkan_params params = pl_vulkan_default_params;
    VkPhysicalDeviceIDProperties ids{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
    VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &ids};
    vkGetPhysicalDeviceProperties2(item.physical, &properties);
    std::memcpy(params.device_uuid, ids.deviceUUID, VK_UUID_SIZE);
    params.async_compute = false;
    params.async_transfer = false;
    params.queue_count = 1;
    params.extensions = extensions.data();
    params.num_extensions = int(extensions.size());
    Producer producer{mailbox, pl_vulkan_create(nullptr, &params)};
    if (!producer.vk) {
        qWarning("libplacebo Vulkan OPAQUE_FD sharing is unavailable");
        return 77;
    }

    if (!run(window, item, producer) || mailbox.consumerFailed()) {
        qCritical("Vulkan mailbox frame verification failed");
        return 1;
    }
    return 0;
}
