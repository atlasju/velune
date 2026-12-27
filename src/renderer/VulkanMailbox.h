#pragma once

#include <libplacebo/vulkan.h>

#include <QSize>

#include <memory>

class QQuickWindow;
class QSGTexture;

class VulkanMailbox final
{
public:
    struct Target {
        enum class Status { Ready, Busy, Unavailable };
        Status status;
        pl_tex texture = nullptr;
    };

    VulkanMailbox();
    ~VulkanMailbox();

    // Producer thread. Render only into the returned texture and finish every
    // Ready target with submitFrame() or cancelFrame(). The pl_vulkan context
    // must use a single queue family. Call resetProducer() before destroying it.
    // Published frames remain available to Qt after producer teardown.
    Target beginFrame(pl_vulkan producer, QSize size, VkFormat format = VK_FORMAT_R8G8B8A8_UNORM);
    bool submitFrame();
    void cancelFrame();
    void resetProducer();

    // Qt render thread. Call updateTexture() from updatePaintNode(), before Qt
    // submits the current scene. The node borrows the texture and must replace
    // its reference before returning from the update. Remove any node reference
    // before resetConsumer(), while the Qt Vulkan device is still alive.
    bool attachConsumer(QQuickWindow *window);
    QSGTexture *updateTexture();
    bool consumerFailed() const;
    void resetConsumer();

private:
    struct Data;
    std::unique_ptr<Data> m_data;
};
