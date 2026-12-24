#pragma once

#include <QByteArray>
#include <QString>
#include <memory>
#include <optional>

namespace muxora {

class OwnX11Server;

struct X11Settings {
    QString display; // As in DISPLAY. Empty: what that says, else one that is running, else one that is started.
    QString program; // To start. Empty: one that is installed.
    bool operator==(const X11Settings&) const = default;
};

// The X server of this computer. It shows the windows of programs that run on
// servers. All of this may be called on any thread, and waits.
class X11Server {
public:
    static void setUp(const X11Settings& settings);
    // Whether there is one, or one that can be started.
    [[nodiscard]] static bool available();
    // Null with an error when it does not get there. One that was started for
    // this ends once nobody holds it.
    [[nodiscard]] static std::shared_ptr<X11Server> get(QString* error);

    [[nodiscard]] const QString& host() const { return host_; }
    [[nodiscard]] int port() const;
    // What lets a program in; empty when it needs nothing. A program that is
    // not trusted gets one with which it cannot reach into the windows of
    // others, or nothing where the X server has no such.
    [[nodiscard]] std::optional<QByteArray> cookie(bool trusted) const;

    ~X11Server();

private:
    X11Server(const QString& host, int display);
    [[nodiscard]] static std::shared_ptr<X11Server> running(const X11Settings& settings);

    QString host_;
    int display_;
    QString xauth_; // The program that knows the cookies; empty: there is none.
    std::unique_ptr<OwnX11Server> own_;
};

} // namespace muxora
