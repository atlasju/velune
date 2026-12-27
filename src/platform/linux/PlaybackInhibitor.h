#pragma once

#include <memory>

namespace Velune::Desktop {

class PlaybackInhibitor
{
public:
    PlaybackInhibitor();
    ~PlaybackInhibitor();

    PlaybackInhibitor(const PlaybackInhibitor &) = delete;
    PlaybackInhibitor &operator=(const PlaybackInhibitor &) = delete;

    void setActive(bool active);

private:
    class Lease;
    std::unique_ptr<Lease> lease_;
};

}
