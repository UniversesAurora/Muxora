#include "command_places.hpp"

#include <utility>

namespace terminal_core::detail {
namespace {

// The library looks at each of them for every line that it wraps anew. With
// so many, 100,000 lines take 20 ms longer.
constexpr size_t most = 1000;

} // namespace

void CommandPlaces::follow(const GhosttyTerminalSemanticPrompt& mark)
{
    if (get<GhosttyTerminalScreen>(terminal_, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN) != GHOSTTY_TERMINAL_SCREEN_PRIMARY)
        return;
    switch (mark.kind) {
    case GHOSTTY_SEMANTIC_PROMPT_PROMPT_START:
        if (mark.prompt_kind != GHOSTTY_SEMANTIC_PROMPT_PROMPT_PRIMARY)
            return;
        end(Command::State::Ended);
        if (prompt_ && !tellsCommands_)
            add(Command::State::Ended);
        track(prompt_, terminal_, pointAt(0, cursorRow(terminal_)));
        break;
    case GHOSTTY_SEMANTIC_PROMPT_OUTPUT_START:
        tellsCommands_ = true;
        end(Command::State::Ended);
        if (!prompt_)
            track(prompt_, terminal_, pointAt(0, cursorRow(terminal_)));
        add(Command::State::Running);
        break;
    case GHOSTTY_SEMANTIC_PROMPT_COMMAND_END:
        tellsCommands_ = true;
        end(!mark.has_exit_code ? Command::State::Ended : mark.exit_code == 0 ? Command::State::Succeeded : Command::State::Failed);
        break;
    default:
        break;
    }
}

void CommandPlaces::stop()
{
    end(Command::State::Ended);
    prompt_.reset();
    tellsCommands_ = false;
}

void CommandPlaces::add(Command::State state)
{
    while (!places_.empty() && (places_.size() == most || !pointOf(places_.front().prompt))) // The history has dropped it.
        places_.pop_front();
    places_.push_back({std::exchange(prompt_, {}), state});
}

void CommandPlaces::end(Command::State state)
{
    if (!places_.empty() && places_.back().state == Command::State::Running)
        places_.back().state = state;
}

QList<Command> CommandPlaces::now() const
{
    QList<Command> commands;
    for (const Place& place : places_) {
        if (const auto point = pointOf(place.prompt))
            commands.append({point->y, place.state});
    }
    return commands;
}

} // namespace terminal_core::detail
