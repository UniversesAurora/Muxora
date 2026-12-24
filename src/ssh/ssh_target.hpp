#pragma once

#include <QString>
#include <QStringList>
#include <functional>
#include <optional>
#include <stop_token>

namespace muxora {

// What the user wants to connect to. Everything left out comes from the
// OpenSSH configuration, or else from its defaults.
struct SshTarget {
    QString host; // An address, or a name the configuration knows.
    QString user;
    int port = 0;
    // Servers to go through, in order. Unset: as the configuration says.
    std::optional<QStringList> jumps;
    // As SshProxy reads it, for the first of all these servers. Empty: as the
    // configuration says.
    QString proxy;
    // Further directives, as in the configuration. They come before its own.
    QStringList options;
    QString directory; // Holds config, known_hosts and keys; empty: ~/.ssh.
    QString userDirectory; // Of Muxora, with its KeyVault. Empty: without that.

    // "user@host:port", each but the host optional; IPv6 addresses with a
    // port in brackets. Empty when it is not that.
    [[nodiscard]] static std::optional<SshTarget> parse(const QString& text);
    [[nodiscard]] QString text() const;

    bool operator==(const SshTarget&) const = default;
};

// Why something did not work out.
struct SshError {
    QString text; // For the user to read.
    bool network = false; // The server cannot be reached now, but perhaps later.
};

// Something only the user can decide while logging in.
struct SshQuestion {
    struct Prompt {
        QString label;
        bool hidden = true;
    };
    QString title;
    QString text;
    QList<Prompt> prompts; // Empty: only a yes is needed.
    QString acceptText;
    bool newHost = false; // Whether to trust a server that is not known yet.
    // Names the password that is asked for, to use it again. Empty: only the
    // user can answer, each time.
    QString secret;
    QString rememberText; // For the choice to save it.
    // Stopped once the login that asks is over, however it went. It may ask
    // more until then, and nobody waits for an answer after that.
    std::stop_token over;
};

// What the user, or somebody who remembers, answers to each prompt.
struct SshAnswer {
    SshAnswer(QStringList answers, std::function<void(bool right)> whetherRight = {})
        : texts(std::move(answers)), judged(std::move(whetherRight))
    {
    }
    QStringList texts;
    std::function<void(bool right)> judged; // Called once the server has decided about a secret.
};
// With nothing for no.
using SshReply = std::function<void(std::optional<SshAnswer>)>;

// Called on the thread that logs in, which waits until reply is called, from
// whichever thread.
using SshAsk = std::function<void(const SshQuestion& question, SshReply reply)>;

} // namespace muxora
