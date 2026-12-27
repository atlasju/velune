#include "SoftwareVideoItem.h"

#include <QDebug>
#include <QImage>
#include <QQuickWindow>
#include <QSGImageNode>

#include <mpv/client.h>
#include <mpv/render.h>

#include <array>
#include <cstdlib>
#include <limits>
#include <utility>

namespace {

QImage allocateFrame(const QSize &size)
{
    // mpv's software scaler can avoid copies with aligned rows and pixels.
    constexpr qsizetype alignment = 64;
    if (size.width() > (std::numeric_limits<qsizetype>::max() - alignment) / qsizetype(sizeof(QRgb)))
        return {};
    const auto stride = (size.width() * qsizetype(sizeof(QRgb)) + alignment - 1) & ~(alignment - 1);
    if (stride > std::numeric_limits<qsizetype>::max() / size.height())
        return {};
    auto *pixels = static_cast<uchar *>(std::aligned_alloc(alignment, stride * size.height()));
    if (!pixels)
        return {};
    return QImage(pixels, size.width(), size.height(), stride, QImage::Format_RGB32, std::free, pixels);
}

class VideoNode final : public QSGNode
{
public:
    explicit VideoNode(const VideoSurface &surface) : m_surface(surface)
    {
        mpv_render_param params[] = {
            {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_SW)},
            {MPV_RENDER_PARAM_INVALID, nullptr}
        };
        const int result = mpv_render_context_create(&m_context, m_surface.playback.get(), params);
        if (result >= 0) {
            mpv_render_context_set_update_callback(m_context, [](void *data) {
                static_cast<VideoSurface *>(data)->requestFrame();
            }, &m_surface);
        }
        m_surface.initialized(result);
    }

    ~VideoNode() override
    {
        if (m_context) {
            m_surface.invalidated();
            mpv_render_context_set_update_callback(m_context, nullptr, nullptr);
            mpv_render_context_free(m_context);
        }
    }

    void update(QQuickWindow *window, const QRectF &rect)
    {
        if (m_imageNode)
            m_imageNode->setRect(rect);
        const auto size = (rect.size() * window->effectiveDevicePixelRatio()).toSize();
        if (!m_context || size.isEmpty())
            return;

        // Qt may share the image's storage while the texture is displayed.
        auto &frame = m_frames[m_nextFrame];
        if (frame.size() != size || !frame.isDetached())
            frame = allocateFrame(size);
        const int result = frame.isNull() ? MPV_ERROR_NOMEM : renderFrame(frame);
        if (result < 0 && result != m_lastRenderError)
            qWarning() << "libmpv software render failed:" << mpv_error_string(result);
        m_lastRenderError = result;
        if (result < 0)
            return;

        auto *texture = window->createTextureFromImage(frame, QQuickWindow::TextureIsOpaque);
        if (!texture)
            return;
        if (!m_imageNode) {
            m_imageNode = window->createImageNode();
            m_imageNode->setOwnsTexture(true);
            m_imageNode->setFiltering(QSGTexture::Linear);
            m_imageNode->setRect(rect);
            m_imageNode->setTexture(texture);
            appendChildNode(m_imageNode);
        } else {
            m_imageNode->setTexture(texture);
        }
        m_imageNode->setSourceRect(QRect(QPoint(), size));
        m_nextFrame = 1 - m_nextFrame;
    }

private:
    int renderFrame(QImage &frame)
    {
        int size[] = {frame.width(), frame.height()};
#if Q_BYTE_ORDER == Q_LITTLE_ENDIAN
        char format[] = "bgr0";
#else
        char format[] = "0rgb";
#endif
        auto stride = std::size_t(frame.bytesPerLine());
        auto *pixels = frame.bits();
        int blockForTargetTime = 0;
        mpv_render_param params[] = {
            {MPV_RENDER_PARAM_SW_SIZE, size},
            {MPV_RENDER_PARAM_SW_FORMAT, format},
            {MPV_RENDER_PARAM_SW_STRIDE, &stride},
            {MPV_RENDER_PARAM_SW_POINTER, pixels},
            {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &blockForTargetTime},
            {MPV_RENDER_PARAM_INVALID, nullptr}
        };
        const int result = mpv_render_context_render(m_context, params);
        if (result < 0)
            return result;

        // mpv leaves the padding channel undefined. QImage::Format_RGB32 requires it to be opaque.
        for (int y = 0; y < frame.height(); ++y) {
            auto *row = reinterpret_cast<QRgb *>(pixels + y * stride);
            for (int x = 0; x < frame.width(); ++x)
                row[x] |= 0xff000000u;
        }
        return result;
    }

    VideoSurface m_surface;
    mpv_render_context *m_context = nullptr;
    QSGImageNode *m_imageNode = nullptr;
    std::array<QImage, 2> m_frames;
    int m_nextFrame = 0;
    int m_lastRenderError = 0;
};

}

SoftwareVideoItem::SoftwareVideoItem(VideoSurface surface, QQuickItem *parent)
    : QQuickItem(parent), m_surface(std::move(surface))
{
    setFlag(ItemHasContents, bool(m_surface.playback));
}

void SoftwareVideoItem::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (m_surface.playback && newGeometry.size() != oldGeometry.size())
        update();
}

QSGNode *SoftwareVideoItem::updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *)
{
    auto *node = static_cast<VideoNode *>(oldNode);
    if (!node)
        node = new VideoNode(m_surface);
    node->update(window(), boundingRect());
    return node;
}
