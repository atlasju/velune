#pragma once

#include <QGuiApplication>
#include <QQuickItem>
#include <QQuickWindow>
#include "Preferences.h"

// Observe the window before Controls accept the event. Hover changes caused by
// showing/hiding a panel are deliberately not considered user input.
class InputMonitor : public QQuickItem
{
    Q_OBJECT
    Q_PROPERTY(QUrl settingsFile READ settingsFile CONSTANT)
public:
    explicit InputMonitor(QQuickItem *parent = nullptr) : QQuickItem(parent)
    {
        connect(this, &QQuickItem::windowChanged, this, [this](QQuickWindow *next) {
            if (observed)
                observed->removeEventFilter(this);
            observed = next;
            if (next)
                next->installEventFilter(this);
        });
    }
    QUrl settingsFile() const {
        return QUrl::fromLocalFile(Preferences().fileName());
    }
    Q_INVOKABLE bool pointerHeld() const {
        return touching || QGuiApplication::mouseButtons() != Qt::NoButton;
    }
signals:
    void activity();
protected:
    bool eventFilter(QObject *, QEvent *event) override {
        switch (event->type()) {
        case QEvent::TouchBegin:
        case QEvent::TouchUpdate:
            touching = true;
            emit activity();
            break;
        case QEvent::TouchEnd:
        case QEvent::TouchCancel:
        case QEvent::WindowDeactivate:
            touching = false;
            break;
        case QEvent::MouseMove:
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::Wheel:
        case QEvent::KeyPress:
        case QEvent::ShortcutOverride:
            emit activity();
            break;
        default: break;
        }
        return false;
    }
private:
    QPointer<QQuickWindow> observed;
    bool touching = false;
};
