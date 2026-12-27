#pragma once

#include "VideoSurface.h"

#include <QQuickItem>

class SoftwareVideoItem final : public QQuickItem
{
public:
    SoftwareVideoItem(VideoSurface surface, QQuickItem *parent);

protected:
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    QSGNode *updatePaintNode(QSGNode *node, UpdatePaintNodeData *) override;

private:
    VideoSurface m_surface;
};
