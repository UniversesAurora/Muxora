#pragma once

#include <QJsonValue>
#include <QList>
#include <QRegularExpression>
#include <QStringList>
#include <optional>

namespace muxora {

// What to do when a line of output matches, as the user has written it:
// [{"match": "...", "notify": "...", "send": "...", "command": "..."}].
struct Trigger {
    QRegularExpression match;
    QString notify;  // Tells the user.
    QString send;    // Types it into the terminal.
    QString command; // Runs a command of the application.

    [[nodiscard]] static QList<Trigger> read(const QJsonValue& rules);
    // What is wrong with the rules, for the user to read; empty for nothing.
    [[nodiscard]] static QString problem(const QJsonValue& rules);
};

// With $0 to $9 replaced by what the parts of the pattern matched.
[[nodiscard]] QString filledIn(const QString& text, const QStringList& captured);

// Answers what a server asks after the login, one after the other:
// [{"expect": "...", "send": "...", "optional": true}].
class LoginScript {
public:
    LoginScript() = default;
    explicit LoginScript(const QJsonValue& steps);
    [[nodiscard]] static QString problem(const QJsonValue& steps);

    [[nodiscard]] bool finished() const { return next_ == steps_.size(); }
    // What to type now. Prompts are lines that are not finished, and are not
    // looked at again when they are.
    [[nodiscard]] std::optional<QString> answer(const QString& line, bool lineFinished);

private:
    struct Step {
        QRegularExpression expect;
        QString send;
        bool optional = false; // The one after it may come at once.
    };
    QList<Step> steps_;
    qsizetype next_ = 0;
    bool lineAnswered_ = false;
};

} // namespace muxora
