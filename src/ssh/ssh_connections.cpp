#include "ssh_connections.hpp"

#include <QCoreApplication>
#include <algorithm>
#include <array>
#include <condition_variable>
#include <list>
#include <mutex>

namespace muxora::ssh_connections {
namespace {

// Somebody logs in, and others who want the same wait for it.
struct Attempt {
    bool over = false;
    bool declined = false;
    SshError error;
};

struct Entry {
    SshTarget target;
    SshConfig config;
    std::weak_ptr<SshConnection> connection;
    std::shared_ptr<Attempt> attempt; // While there is one.
    bool forwards = false; // Passes on the ports that the configuration names,
    std::weak_ptr<void> terminals; // as long as one of those is there.
};

std::mutex mutex;
std::condition_variable_any changed;
std::list<Entry> entries;

// Nothing when there is no server with this name.
std::optional<SshConfig> configFor(const SshTarget& target, const SshConnection::Login& login, SshError* error)
{
    SshConfig config = SshConfig::resolve(target, login.stop);
    if (!config.host().isEmpty())
        return config;
    *error = {QCoreApplication::translate("Muxora", "Could not resolve host %1.").arg(target.host), true};
    return {};
}

} // namespace

std::shared_ptr<SshConnection> openAlone(const SshTarget& target, const SshConnection::Login& login, SshError* error)
{
    const std::optional<SshConfig> config = configFor(target, login, error);
    bool declined = false;
    return config ? SshConnection::open(target, *config, login, false, error, &declined) : nullptr;
}

Use open(const SshTarget& target, const SshConnection::Login& login, SshError* error)
{
    const std::optional<SshConfig> found = configFor(target, login, error);
    if (!found)
        return {};
    const SshConfig& config = *found;
    // One connection passes on ports for all. One that others only go through
    // does not, as with ssh.
    const bool named = std::ranges::any_of(std::array{"localforward", "remoteforward", "dynamicforward"},
                                           [&](const char* option) { return !config.lines(option).isEmpty(); });
    const bool wants = login.forwards && login.depth == 0 && named;
    std::shared_ptr<void> forwards;
    bool passes = false;
    std::unique_lock lock(mutex);
    std::list<Entry>::iterator entry;
    for (bool told = false;;) {
        entries.remove_if([](const Entry& old) { return !old.attempt && old.connection.expired(); });
        const auto same = [&](const Entry& other) { return other.target == target && other.config == config; };
        entry = entries.end();
        if (wants) {
            entry = std::ranges::find_if(entries, [&](const Entry& other) {
                const auto connection = other.connection.lock();
                forwards = other.terminals.lock();
                return same(other) && other.forwards && (other.attempt || (forwards && connection && !connection->lost()));
            });
            passes = entry == entries.end();
            if (passes)
                forwards.reset();
        }
        if (!passes && (!wants || !entry->attempt))
            entry = std::ranges::find_if(entries, [&](const Entry& other) {
                const auto connection = other.connection.lock();
                return same(other) && (other.attempt || (connection && connection->takesMore()));
            });
        if (entry == entries.end())
            break;
        if (auto connection = entry->connection.lock())
            return {connection, forwards};
        if (!std::exchange(told, true)) {
            lock.unlock(); // It may take a while to show.
            login.progress(QCoreApplication::translate("Muxora", "Waiting for another login to %1…").arg(target.host));
            if (login.waits)
                login.waits();
            lock.lock();
            continue; // It may be over.
        }
        const std::shared_ptr<Attempt> attempt = entry->attempt;
        if (!changed.wait(lock, login.stop, [&] { return attempt->over; }))
            return {};
        // What went wrong there would go wrong here, but the user may want
        // this one if not the other.
        if (!attempt->error.text.isEmpty() && !attempt->declined) {
            *error = attempt->error;
            return {};
        }
    }

    const auto attempt = std::make_shared<Attempt>();
    entry = entries.insert(entries.end(), Entry{target, config, {}, attempt, passes});
    lock.unlock();
    std::shared_ptr<SshConnection> connection = SshConnection::open(target, config, login, passes, &attempt->error, &attempt->declined);
    if (connection) {
        connection->prepareLends();
        connection->serve();
    }
    *error = attempt->error;
    if (connection && passes)
        forwards = std::shared_ptr<void>(connection.get(), [connection](void*) { connection->stopForwards(); });
    lock.lock();
    attempt->over = true;
    entry->connection = connection;
    entry->terminals = forwards;
    entry->attempt.reset();
    changed.notify_all();
    return {connection, forwards};
}

} // namespace muxora::ssh_connections
