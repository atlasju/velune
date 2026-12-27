#pragma once
#include "VideoSurface.h"
#include <QQuickItem>
#include <memory>

class QVulkanInstance;

class VulkanSetup final
{
public:
    VulkanSetup();
    ~VulkanSetup();
    bool enable();
private:
    std::unique_ptr<QVulkanInstance> m_instance;
};

// Shared by the VO and Qt scene graph. Destroy only after mpv_terminate_destroy.
class VulkanOutput final
{
public:
    VulkanOutput();
    ~VulkanOutput();
    int configure(mpv_handle *player, std::function<void()> update);
    struct State;
    std::unique_ptr<State> state;
};

class VulkanVideoItem final : public QQuickItem
{
public:
    VulkanVideoItem(VideoSurface surface, VulkanOutput *output, QQuickItem *parent);
protected:
    QSGNode *updatePaintNode(QSGNode *node, UpdatePaintNodeData *) override;
private:
    VideoSurface m_surface;
    VulkanOutput *m_output;
};
