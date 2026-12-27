#pragma once

#include <memory>

class QWindow;

namespace Velune::Desktop {

class WaylandIdle
{
public:
    WaylandIdle();
    ~WaylandIdle();

    WaylandIdle(const WaylandIdle &) = delete;
    WaylandIdle &operator=(const WaylandIdle &) = delete;

    // The window can be null before the video item joins a window.
    void setActive(QWindow *window, bool active);

private:
    class State;
    std::unique_ptr<State> state_;
};

}
