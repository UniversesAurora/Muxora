#pragma once

#include <window_system/layout_model.hpp>

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocalServer>
#include <QObject>
#include <chrono>
#include <exception>
#include <functional>
#include <optional>
#include <utility>

class QImage;
class QLocalSocket;

namespace window_system {
class QuickWorkspace;
class SettingsRegistry;
class WindowManager;
}

namespace muxora {

// What an AI program wants a tool to do. Its arguments are as the tool
// declares them in mcpTools().
struct AiCall {
    QJsonObject arguments;
    QString client;                 // What the AI program calls itself.
    window_system::PaneId terminal; // Where the AI program runs; null elsewhere.
    window_system::PaneId shown;    // What the user was looking at when it came.
    bool network = false;           // Others with the same name and address share its connection.
};

// A tool throws it when it cannot do what it was asked. The text is for the
// AI, which may try again, so it says what would work.
struct AiError : std::exception {
    AiError(QString text) : text(std::move(text)) {}
    QString text;
};

// The longest that a tool may take: Codex gives up on one after 60 seconds.
constexpr std::chrono::seconds mostAiTime(50);

// The most text to answer with: Claude Code takes 25,000 tokens from a tool,
// and a Chinese character can be one.
constexpr qsizetype mostAiText = 20'000;

// The value of an argument, for the user to read.
[[nodiscard]] QString aiArgumentText(const QJsonValue& value);

// The answer that somebody waits for. A tool that needs time keeps it and
// belongs to it: it is destroyed when it has been given, and when nobody waits
// any more.
class AiAnswer final : public QObject {
    Q_OBJECT

public:
    using Send = std::function<void(const QJsonArray& content, bool isError)>;
    AiAnswer(Send send, QObject* parent) : QObject(parent), send_(std::move(send)) {}

    void give(const QJsonObject& facts, const QString& text = {}); // Text as it is: what a terminal or a file contains.
    void give(const QString& text);
    void give(const QImage& picture);
    void fail(const QString& text);

private:
    void finish(const QJsonArray& content, bool isError);

    Send send_;
};

using AiTool = std::function<void(const AiCall& call, AiAnswer& answer)>;

// What the user allows or forbids on its own.
enum class AiPermission { ReadTerminals, ReadFiles, SeeWindows, UseTerminals, Open, ChangeFiles, ChangeSessions, ChangeSettings, Control };

// Lets AI programs in through muxora-mcp, as far as the user allows it. Until
// then nothing listens.
class AiAccess final : public QObject {
    Q_OBJECT

public:
    static void declareSettings(window_system::SettingsRegistry& settings);
    [[nodiscard]] static bool isOn(const window_system::SettingsRegistry& settings);

    AiAccess(window_system::WindowManager& windows, const window_system::QuickWorkspace& workspace, QObject* parent = nullptr);

    // One that tells what there is, which every AI program may know.
    void addTool(const QString& name, AiTool tool);
    // `action` is what it does, for the question "Let … %2?". `describe` makes
    // its arguments something the user understands.
    void addTool(const QString& name, AiPermission permission, const QString& action, AiTool tool,
                 std::function<void(const AiCall&, QJsonObject&)> describe = {});
    // While it is, no AI program can see or do anything.
    void setLocked(bool locked);

private:
    struct Tool {
        std::optional<AiPermission> permission;
        QString action;
        AiTool run;
        std::function<void(const AiCall&, QJsonObject&)> describe;
    };

    void apply();
    void pause(bool paused);
    void endCalls(const QString& reason);
    [[nodiscard]] QString whyNot(const QString& name) const;
    void run(const AiTool& tool, const AiCall& call, AiAnswer& answer);
    void ask(QLocalSocket* socket, const QString& name, const AiCall& call, AiAnswer& answer);
    void accept();
    void receive(QLocalSocket* socket);
    void call(QLocalSocket* socket, const QJsonObject& message);

    window_system::WindowManager& windows_;
    const window_system::QuickWorkspace& workspace_;
    window_system::SettingsRegistry& settings_;
    QLocalServer server_{this};
    QHash<QString, Tool> tools_;
    bool paused_ = false;
    bool locked_ = false;
};

} // namespace muxora
