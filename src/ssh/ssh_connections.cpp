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
    bool forwards = false; // Passes on the ports that the configuration names.
};

std::mutex mutex;
std::condition_variable_any changed;
std::list<Entry> entries;

} // namespace

std::shared_ptr<SshConnection> open(const SshTarget& target, const SshConnection::Login& login, SshError* error)
{
    const SshConfig config = SshConfig::resolve(target, login.stop);
    // One connection passes on ports for all. One that others only go through
    // does not, as with ssh.
    const bool named = std::ranges::any_of(std::array{"localforward", "remoteforward", "dynamicforward"},
                                           [&](const char* option) { return !config.lines(option).isEmpty(); });
    const bool wants = login.forwards && login.depth == 0 && named;
    bool forwards = false;
    std::unique_lock lock(mutex);
    std::list<Entry>::iterator entry;
    for (bool told = false;;) {
        entries.remove_if([](const Entry& old) { return !old.attempt && old.connection.expired(); });
        const auto same = [&](const Entry& other) { return other.target == target && other.config == config; };
        const bool passed = std::ranges::any_of(entries, [&](const Entry& other) { return same(other) && other.forwards; });
        entry = std::ranges::find_if(entries, [&](const Entry& other) {
            const auto connection = other.connection.lock();
            return same(other) && (!wants || passed) && (other.attempt || (connection && connection->takesMore()));
        });
        forwards = wants && !passed;
        if (entry == entries.end())
            break;
        if (auto connection = entry->connection.lock())
            return connection;
        if (!std::exchange(told, true)) {
            lock.unlock(); // It may take a while to show.
            login.progress(QCoreApplication::translate("Muxora", "Waiting for another login to %1…").arg(target.host));
            lock.lock();
            continue; // It may be over.
        }
        const std::shared_ptr<Attempt> attempt = entry->attempt;
        if (!changed.wait(lock, login.stop, [&] { return attempt->over; }))
            return nullptr;
        // What went wrong there would go wrong here, but the user may want
        // this one if not the other.
        if (!attempt->error.text.isEmpty() && !attempt->declined) {
            *error = attempt->error;
            return nullptr;
        }
    }

    const auto attempt = std::make_shared<Attempt>();
    entry = entries.insert(entries.end(), Entry{target, config, {}, attempt, forwards});
    lock.unlock();
    std::shared_ptr<SshConnection> connection = SshConnection::open(target, config, login, forwards, &attempt->error, &attempt->declined);
    *error = attempt->error;
    lock.lock();
    attempt->over = true;
    entry->connection = connection;
    entry->attempt.reset();
    changed.notify_all();
    return connection;
}

} // namespace muxora::ssh_connections
