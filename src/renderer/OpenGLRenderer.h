#pragma once

#include "VideoSurface.h"

#include <QQuickFramebufferObject>

class OpenGLVideoItem final : public QQuickFramebufferObject
{
public:
    OpenGLVideoItem(VideoSurface surface, QQuickItem *parent);
    Renderer *createRenderer() const override;

private:
    VideoSurface m_surface;
};
