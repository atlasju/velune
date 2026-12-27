#include "WaylandIdle.h"

#include <QGuiApplication>

#if QT_CONFIG(wayland)
#include "idle-inhibit-unstable-v1-client-protocol.h"

#include <QPlatformSurfaceEvent>
#include <QPointer>
#include <QWindow>
#include <qpa/qplatformwindow_p.h>

#include <cstring>
#include <utility>
#endif

namespace Velune::Desktop {

#if QT_CONFIG(wayland)
namespace {

using NativeWindow = QNativeInterface::Private::QWaylandWindow;

wl_display *waylandDisplay()
{
    auto *app = qobject_cast<QGuiApplication *>(QCoreApplication::instance());
    auto *native = app ? app->nativeInterface<QNativeInterface::QWaylandApplication>() : nullptr;
    return native ? native->display() : nullptr;
}

}

class WaylandIdle::State : public QObject
{
public:
    ~State() override { clearRegistry(); }

    void setActive(QWindow *window, bool active)
    {
        active_ = active;
        if (window_ != window) {
            detachWindow();
            window_ = window;
            if (window) {
                window->installEventFilter(this);
                connect(window, &QWindow::visibleChanged, this, &State::refresh);
                connect(window, &QObject::destroyed, this, &State::clearRegistry);
                watchNativeWindow();
            } else {
                clearRegistry();
            }
        }
        refresh();
    }

private:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::PlatformSurface) {
            const auto type = static_cast<QPlatformSurfaceEvent *>(event)->surfaceEventType();
            if (type == QPlatformSurfaceEvent::SurfaceCreated) {
                watchNativeWindow();
                refresh();
            } else {
                detachNativeWindow();
            }
        }
        return false;
    }

    void watchNativeWindow()
    {
        auto *native = window_->nativeInterface<NativeWindow>();
        if (nativeWindow_ == native)
            return;

        detachNativeWindow();
        nativeWindow_ = native;
        if (!native)
            return;
        connect(native, &NativeWindow::surfaceCreated, this, &State::refresh);
        connect(native, &NativeWindow::surfaceRoleCreated, this, &State::refresh);
        connect(native, &NativeWindow::surfaceRoleDestroyed, this, &State::release);
        connect(native, &NativeWindow::surfaceDestroyed, this, [this] {
            release();
            if (display_ && waylandDisplay() == display_ && wl_display_get_error(display_))
                clearRegistry();
        });
    }

    void detachNativeWindow()
    {
        release();
        if (nativeWindow_)
            disconnect(nativeWindow_, nullptr, this, nullptr);
        nativeWindow_.clear();
    }

    void detachWindow()
    {
        detachNativeWindow();
        if (window_) {
            window_->removeEventFilter(this);
            disconnect(window_, nullptr, this, nullptr);
        }
    }

    void refresh()
    {
        if (!active_ || !window_ || !window_->isVisible() || !nativeWindow_) {
            release();
            return;
        }

        auto *display = waylandDisplay();
        if (display_ != display)
            clearRegistry();
        if (!display || wl_display_get_error(display))
            return;
        if (!registry_) {
            // Qt dispatches the default queue on the GUI thread. A round trip would
            // block the event loop and could dispatch unrelated Qt window events.
            static constexpr wl_registry_listener listener = {globalAdded, globalRemoved};
            registry_ = wl_display_get_registry(display);
            if (!registry_)
                return;
            display_ = display;
            wl_registry_add_listener(registry_, &listener, this);
            wl_display_flush(display_);
        }

        if (auto *surface = nativeWindow_->surface(); surface && manager_ && !inhibitor_) {
            inhibitor_ = zwp_idle_inhibit_manager_v1_create_inhibitor(manager_, surface);
            wl_display_flush(display_);
        }
    }

    static void globalAdded(void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t)
    {
        auto *self = static_cast<State *>(data);
        const auto &idleManager = zwp_idle_inhibit_manager_v1_interface;
        if (self->manager_ || std::strcmp(interface, idleManager.name) != 0)
            return;
        self->manager_ = static_cast<zwp_idle_inhibit_manager_v1 *>(wl_registry_bind(registry, name, &idleManager, 1));
        self->managerName_ = name;
        self->refresh();
    }

    static void globalRemoved(void *data, wl_registry *, uint32_t name)
    {
        auto *self = static_cast<State *>(data);
        if (self->manager_ && name == self->managerName_) {
            self->release();
            zwp_idle_inhibit_manager_v1_destroy(std::exchange(self->manager_, nullptr));
            wl_display_flush(self->display_);
        }
    }

    void release()
    {
        if (auto *inhibitor = std::exchange(inhibitor_, nullptr); inhibitor && waylandDisplay() == display_) {
            zwp_idle_inhibitor_v1_destroy(inhibitor);
            wl_display_flush(display_);
        }
    }

    void clearRegistry()
    {
        release();
        auto *manager = std::exchange(manager_, nullptr);
        auto *registry = std::exchange(registry_, nullptr);
        auto *display = std::exchange(display_, nullptr);
        if (display && waylandDisplay() == display) {
            if (manager)
                zwp_idle_inhibit_manager_v1_destroy(manager);
            if (registry)
                wl_registry_destroy(registry);
            wl_display_flush(display);
        }
    }

    QPointer<QWindow> window_;
    QPointer<NativeWindow> nativeWindow_;
    bool active_ = false;
    wl_display *display_ = nullptr;
    wl_registry *registry_ = nullptr;
    zwp_idle_inhibit_manager_v1 *manager_ = nullptr;
    zwp_idle_inhibitor_v1 *inhibitor_ = nullptr;
    uint32_t managerName_ = 0;
};

void WaylandIdle::setActive(QWindow *window, bool active)
{
    if (!state_ && window && active && waylandDisplay())
        state_ = std::make_unique<State>();
    if (state_)
        state_->setActive(window, active);
}
#else
class WaylandIdle::State {};

void WaylandIdle::setActive(QWindow *, bool)
{
}
#endif

WaylandIdle::WaylandIdle() = default;
WaylandIdle::~WaylandIdle() = default;

}
