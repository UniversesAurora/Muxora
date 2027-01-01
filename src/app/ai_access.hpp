#pragma once

#include <window_system/layout_model.hpp>

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocalServer>
#include <QObject>
#include <functional>

class QImage;
class QLocalSocket;

namespace window_system {
class SettingsRegistry;
}

namespace muxora {

// What an AI program wants a tool to do. Its arguments are as the tool
// declares them in mcpTools().
struct AiCall {
    QJsonObject arguments;
    QString client;                 // What the AI program calls itself.
    window_system::PaneId terminal; // Where the AI program runs; null elsewhere.
};

// A tool throws it when it cannot do what it was asked. The text is for the
// AI, which may try again, so it says what would work.
struct AiError {
    QString text;
};

// The most text to answer with: Claude Code takes 25,000 tokens from a tool,
// and a Chinese character can be one.
constexpr qsizetype mostAiText = 20'000;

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

// Lets AI programs in through muxora-mcp, as far as the user allows it. Until
// then nothing listens.
class AiAccess final : public QObject {
    Q_OBJECT

public:
    static void declareSettings(window_system::SettingsRegistry& settings);

    explicit AiAccess(window_system::SettingsRegistry& settings, QObject* parent = nullptr);

    void addTool(const QString& name, AiTool tool);

private:
    void apply();
    void accept();
    void receive(QLocalSocket* socket);
    void call(QLocalSocket* socket, const QJsonObject& message);

    window_system::SettingsRegistry& settings_;
    QLocalServer server_;
    QHash<QString, AiTool> tools_;
};

} // namespace muxora
