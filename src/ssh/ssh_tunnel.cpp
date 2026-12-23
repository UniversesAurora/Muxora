#include "ssh_tunnel.hpp"

#include "ssh_connections.hpp"
#include "ssh_listeners.hpp"
#include "ssh_loop.hpp"

#include <QCoreApplication>
#include <mutex>
#include <thread>

namespace muxora {

// Holds its connection, which holds it in turn until it is over.
class SshTunnel::Run final : public SshUser, public std::enable_shared_from_this<Run> {
public:
    Run(const SshTarget& target, const SshForward& forward, bool atServer, SshAsk ask, Callbacks callbacks, SshTunnelEnd before)
        : target_(target)
        , forward_(forward)
        , atServer_(atServer)
        , ask_(std::move(ask))
        , before_(std::move(before))
        , callbacks_(std::move(callbacks))
    {
    }
    ~Run() override { end->give(true); }

    const SshTunnelEnd end = std::make_shared<Answer<bool>>();

    void start()
    {
        std::thread([self = shared_from_this()] { self->connect(); }).detach();
    }

    void stop()
    {
        {
            const std::lock_guard lock(mutex_);
            callbacks_ = {};
        }
        forward_.route.traffic->stopped = true;
        stop_.request_stop();
        const std::lock_guard lock(mutex_);
        if (loop_)
            loop_->post([] {});
    }

    bool takeTurn() override
    {
        const bool lost = connection_->lost();
        if (!stop_.stop_requested() && !lost && !failed_)
            return true;
        if (lost && !failed_)
            finish({QCoreApplication::translate("Muxora", "The connection to %1 was lost.").arg(connection_->name()), true});
        // The listener ends by itself, and must have a connection until then.
        if (listener_.use_count() > 1)
            return true;
        // Here, as the last to hold this may be another thread.
        listener_.reset();
        connection_.reset();
        return false;
    }

private:
    void connect()
    {
        SshConnection::Login login;
        login.ask = ask_;
        login.stop = stop_.get_token();
        login.progress = login.notice = [this](const QString& text) { call(&Callbacks::progress, text); };
        login.forwards = false; // They are for terminals.
        SshError error;
        connection_ = ssh_connections::open(target_, login, &error).connection;
        if (!connection_) {
            finish(error);
            return;
        }
        if (before_ && !before_->wait(stop_.get_token())) // It may have the port still.
            return;
        if (atServer_) {
            listener_ = std::make_shared<SshRemoteListener>(*connection_, forward_, [this](const QString& problem) {
                failed_ = !problem.isEmpty();
                if (failed_)
                    finish({QCoreApplication::translate("Muxora", "The server does not listen at port %1: %2").arg(forward_.port).arg(problem)});
                else
                    call(&Callbacks::opened);
            });
        } else {
            QString problem;
            auto sockets = listenAt(forward_.address, forward_.port, &problem);
            if (sockets.empty()) {
                finish({QCoreApplication::translate("Muxora", "This computer does not listen at port %1: %2").arg(forward_.port).arg(problem)});
                connection_.reset();
                return;
            }
            listener_ = std::make_shared<SshLocalListener>(*connection_, forward_, std::move(sockets));
            call(&Callbacks::opened);
        }
        {
            const std::lock_guard lock(mutex_);
            loop_ = &connection_->loop();
        }
        const std::shared_ptr<SshConnection> connection = connection_;
        connection->add(listener_);
        connection->add(shared_from_this());
    }

    template <typename... Arguments>
    void call(std::function<void(Arguments...)> Callbacks::* callback, const std::type_identity_t<Arguments>&... arguments)
    {
        const std::lock_guard lock(mutex_);
        if (const auto& function = callbacks_.*callback)
            function(arguments...);
    }

    void finish(const SshError& error)
    {
        call(&Callbacks::ended, error);
        const std::lock_guard lock(mutex_);
        callbacks_ = {};
    }

    const SshTarget target_;
    const SshForward forward_;
    const bool atServer_;
    const SshAsk ask_;
    const SshTunnelEnd before_;
    std::stop_source stop_;
    std::shared_ptr<SshConnection> connection_;
    std::shared_ptr<SshUser> listener_;
    bool failed_ = false; // Of the loop.

    std::mutex mutex_;
    Callbacks callbacks_;
    SshLoop* loop_ = nullptr; // Once it is there.
};

SshTunnel::SshTunnel(const SshTarget& target, const SshForward& forward, bool atServer, SshAsk ask, Callbacks callbacks,
                     SshTunnelEnd before)
    : traffic_(std::make_shared<SshTraffic>())
{
    SshForward counted = forward;
    counted.route.traffic = traffic_;
    run_ = std::make_shared<Run>(target, counted, atServer, std::move(ask), std::move(callbacks), std::move(before));
    run_->start();
}

SshTunnel::~SshTunnel()
{
    run_->stop();
}

SshTunnelEnd SshTunnel::end() const
{
    return run_->end;
}

} // namespace muxora
