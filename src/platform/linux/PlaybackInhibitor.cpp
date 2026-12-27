#include "PlaybackInhibitor.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QHash>
#include <QUuid>

#include <iterator>
#include <optional>
#include <utility>

namespace Velune::Desktop {
namespace {

using namespace Qt::StringLiterals;

struct Endpoint {
    QLatin1StringView service;
    QLatin1StringView path;
    QLatin1StringView releaseMethod;
};

constexpr auto freedesktopScreenSaver = "org.freedesktop.ScreenSaver"_L1;
constexpr auto gnomeSessionManager = "org.gnome.SessionManager"_L1;
constexpr Endpoint endpoints[] = {
    {freedesktopScreenSaver, "/org/freedesktop/ScreenSaver"_L1, "UnInhibit"_L1},
    {freedesktopScreenSaver, "/ScreenSaver"_L1, "UnInhibit"_L1},
    // GNOME, Cinnamon and MATE expose the same session manager interface.
    {gnomeSessionManager, "/org/gnome/SessionManager"_L1, "Uninhibit"_L1},
    {"org.xfce.ScreenSaver"_L1, "/org/xfce/ScreenSaver"_L1, "UnInhibit"_L1},
    {"org.mate.ScreenSaver"_L1, "/org/mate/ScreenSaver"_L1, "UnInhibit"_L1},
};
constexpr uint inhibitSessionIdle = 8;
constexpr int inhibitTimeoutMs = 1500;

}

class PlaybackInhibitor::Lease : public QObject
{
public:
    Lease()
        : bus_(QDBusConnection::connectToBus(QDBusConnection::SessionBus,
            QStringLiteral("velune-playback-") + QUuid::createUuid().toString(QUuid::WithoutBraces)))
    {
        if (!bus_.isConnected())
            return;

        QStringList serviceNames;
        for (const auto &endpoint : endpoints)
            serviceNames.append(endpoint.service);
        serviceNames.removeDuplicates();
        services_.setConnection(bus_);
        services_.setWatchedServices(serviceNames);
        connect(&services_, &QDBusServiceWatcher::serviceOwnerChanged, this,
            [this](const QString &service, const QString &, const QString &owner) {
                observedOwners_.insert(service, owner);
                if (cookie_) {
                    if (service != endpoint_->service || owner == owner_)
                        return;
                    release();
                } else if (acquiring_) {
                    // Retry the search if a service appeared after we had already tried it.
                    retry_ |= !owner.isEmpty();
                    return;
                } else if (owner.isEmpty()) {
                    return;
                }
                nextEndpoint_ = 0;
                acquire();
            });
        acquire();
    }

    ~Lease() override
    {
        release();
        // The private connection also releases any inhibit whose reply is still pending.
        QDBusConnection::disconnectFromBus(bus_.name());
    }

private:
    void acquire()
    {
        if (nextEndpoint_ == std::size(endpoints)) {
            if (!std::exchange(retry_, false))
                return;
            nextEndpoint_ = 0;
        }

        const auto *endpoint = &endpoints[nextEndpoint_++];
        auto request = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.DBus"),
            QStringLiteral("/org/freedesktop/DBus"), QStringLiteral("org.freedesktop.DBus"),
            QStringLiteral("GetNameOwner"));
        request << QString(endpoint->service);
        acquiring_ = true;
        auto *watcher = new QDBusPendingCallWatcher(bus_.asyncCall(request, inhibitTimeoutMs), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, endpoint](QDBusPendingCallWatcher *finished) {
            const QDBusPendingReply<QString> reply = *finished;
            finished->deleteLater();
            if (reply.isValid()) {
                inhibit(endpoint, reply.value());
            } else {
                acquiring_ = false;
                acquire();
            }
        });
    }

    void inhibit(const Endpoint *endpoint, const QString &owner)
    {
        auto request = QDBusMessage::createMethodCall(owner, endpoint->path, endpoint->service, QStringLiteral("Inhibit"));
        request << QStringLiteral("velune");
        if (endpoint->service == gnomeSessionManager)
            request << 0u; // No X11 window ID is needed for idle inhibition.
        request << QStringLiteral("Playing a video");
        if (endpoint->service == gnomeSessionManager)
            request << inhibitSessionIdle;

        auto *watcher = new QDBusPendingCallWatcher(bus_.asyncCall(request, inhibitTimeoutMs), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, endpoint, owner](QDBusPendingCallWatcher *finished) {
            const QDBusPendingReply<uint> reply = *finished;
            finished->deleteLater();
            acquiring_ = false;
            if (reply.isValid()) {
                endpoint_ = endpoint;
                cookie_ = reply.value();
                owner_ = owner;
                if (observedOwners_.value(endpoint->service, owner_) == owner_) {
                    retry_ = false;
                    return;
                }
                // The service changed owners while Inhibit was in flight.
                release();
            }
            acquire();
        });
    }

    void release()
    {
        if (!cookie_)
            return;

        // A new owner could reuse the same cookie. Address the service that issued ours.
        auto request = QDBusMessage::createMethodCall(owner_, endpoint_->path, endpoint_->service,
            endpoint_->releaseMethod);
        request << *cookie_;
        bus_.send(request);
        cookie_.reset();
    }

    QDBusConnection bus_;
    QDBusServiceWatcher services_;
    QHash<QString, QString> observedOwners_;
    std::size_t nextEndpoint_ = 0;
    bool acquiring_ = false;
    bool retry_ = false;
    const Endpoint *endpoint_ = nullptr;
    std::optional<uint> cookie_;
    QString owner_;
};

PlaybackInhibitor::PlaybackInhibitor() = default;
PlaybackInhibitor::~PlaybackInhibitor() = default;

void PlaybackInhibitor::setActive(bool active)
{
    if (!active)
        lease_.reset();
    else if (!lease_)
        lease_ = std::make_unique<Lease>();
}

}
