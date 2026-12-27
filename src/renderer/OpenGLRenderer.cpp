#include "OpenGLRenderer.h"

#include <QDebug>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QQuickOpenGLUtils>

#include <mpv/client.h>
#include <mpv/render_gl.h>

#include <utility>

namespace {
class OpenGLRenderer final : public QQuickFramebufferObject::Renderer
{
public:
    explicit OpenGLRenderer(const VideoSurface &surface) : m_surface(surface) {}
    ~OpenGLRenderer() override;

    void render() override;

private:
    void initialize(QOpenGLContext *gl);

    VideoSurface m_surface;
    mpv_render_context *m_context = nullptr;
    bool m_attemptedInitialization = false;
    int m_lastRenderError = 0;
};

void *getOpenGLProcAddress(void *context, const char *name)
{
    auto *gl = static_cast<QOpenGLContext *>(context);
    return reinterpret_cast<void *>(gl->getProcAddress(QByteArray(name)));
}

mpv_render_param nativeDisplayParameter(Platform::NativeDisplay display)
{
    switch (display.type) {
    case Platform::NativeDisplay::Type::X11:
        return {MPV_RENDER_PARAM_X11_DISPLAY, display.handle};
    case Platform::NativeDisplay::Type::Wayland:
        return {MPV_RENDER_PARAM_WL_DISPLAY, display.handle};
    case Platform::NativeDisplay::Type::Unavailable:
        return {MPV_RENDER_PARAM_INVALID, nullptr};
    }
    return {MPV_RENDER_PARAM_INVALID, nullptr};
}

OpenGLRenderer::~OpenGLRenderer()
{
    if (m_context) {
        m_surface.invalidated();
        mpv_render_context_set_update_callback(m_context, nullptr, nullptr);
        mpv_render_context_free(m_context);
    }
}

void OpenGLRenderer::render()
{
    QQuickOpenGLUtils::resetOpenGLState();
    auto *gl = QOpenGLContext::currentContext();
    auto *fbo = framebufferObject();

    if (m_surface.playback && !m_attemptedInitialization) {
        initialize(gl);
    }

    if (m_context) {
        mpv_opengl_fbo target{
            .fbo = static_cast<int>(fbo->handle()),
            .w = fbo->width(),
            .h = fbo->height(),
            .internal_format = 0
        };
        mpv_render_param params[] = {
            {MPV_RENDER_PARAM_OPENGL_FBO, &target},
            {MPV_RENDER_PARAM_INVALID, nullptr}
        };
        const int result = mpv_render_context_render(m_context, params);
        if (result < 0 && result != m_lastRenderError) {
            qWarning() << "libmpv render failed:" << QString::fromUtf8(mpv_error_string(result));
        }
        m_lastRenderError = result;
    } else if (fbo->bind()) {
        auto *functions = gl->functions();
        functions->glClearColor(0, 0, 0, 1);
        functions->glClear(GL_COLOR_BUFFER_BIT);
    }

    QQuickOpenGLUtils::resetOpenGLState();
}

void OpenGLRenderer::initialize(QOpenGLContext *gl)
{
    m_attemptedInitialization = true;
    mpv_opengl_init_params glParams{};
    glParams.get_proc_address = getOpenGLProcAddress;
    glParams.get_proc_address_ctx = gl;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_OPENGL)},
        {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &glParams},
        nativeDisplayParameter(m_surface.display),
        {MPV_RENDER_PARAM_INVALID, nullptr}
    };
    const int result = mpv_render_context_create(&m_context, m_surface.playback.get(), params);
    if (result >= 0) {
        mpv_render_context_set_update_callback(m_context, [](void *data) {
            (*static_cast<std::function<void()> *>(data))();
        }, &m_surface.requestFrame);
    }
    m_surface.initialized(result);
}
}

OpenGLVideoItem::OpenGLVideoItem(VideoSurface surface, QQuickItem *parent)
    : QQuickFramebufferObject(parent), m_surface(std::move(surface))
{
}

QQuickFramebufferObject::Renderer *OpenGLVideoItem::createRenderer() const
{
    return new OpenGLRenderer(m_surface);
}
