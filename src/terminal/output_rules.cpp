#include "output_rules.hpp"

#include "color_scheme.hpp"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <functional>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

QString problemOf(const QJsonValue& rules, const QString& pattern, const QStringList& actions, const QStringList& switches = {})
{
    int number = 0;
    for (const QJsonValue rule : rules.toArray()) {
        ++number;
        const QJsonObject object = rule.toObject();
        for (auto part = object.begin(); part != object.end(); ++part) {
            const bool known = switches.contains(part.key()) ? part->isBool()
                                                             : (part.key() == pattern || actions.contains(part.key())) && part->isString();
            if (!known)
                return QCoreApplication::translate("Muxora", "Rule %1: “%2” is not known or has a value of another kind.").arg(number).arg(part.key());
        }
        const QRegularExpression expression(object.value(pattern).toString());
        if (!expression.isValid())
            return QCoreApplication::translate("Muxora", "Rule %1: %2").arg(number).arg(expression.errorString());
        if (!object.contains(pattern) || std::ranges::none_of(actions, [&](const QString& action) { return object.contains(action); }))
            return QCoreApplication::translate("Muxora", "Rule %1 needs “%2” and one of: %3").arg(number).arg(pattern, actions.join(u", "_s));
    }
    return {};
}

} // namespace

QList<Trigger> Trigger::read(const QJsonValue& rules)
{
    QList<Trigger> result;
    for (const QJsonValue rule : rules.toArray())
        result << Trigger{QRegularExpression(rule["match"].toString()), rule["notify"].toString(), rule["send"].toString(), rule["command"].toString(),
                          rule["foreground"].toString(), rule["background"].toString()};
    return result;
}

QString Trigger::problem(const QJsonValue& rules)
{
    const QString problem = problemOf(rules, u"match"_s, {u"foreground"_s, u"background"_s, u"notify"_s, u"send"_s, u"command"_s});
    if (!problem.isEmpty())
        return problem;
    for (const Trigger& trigger : read(rules)) {
        for (const QString& color : {trigger.foreground, trigger.background}) {
            if (!color.isEmpty() && !colorOf(color, {}))
                return QCoreApplication::translate("Muxora", "“%1” is no color such as red, brightRed or #1e90ff.").arg(color);
        }
    }
    return {};
}

QList<terminal_core::HighlightRule> Trigger::highlights(const QList<Trigger>& triggers, const terminal_core::Colors& colors)
{
    QList<terminal_core::HighlightRule> result;
    for (const Trigger& trigger : triggers) {
        if (!trigger.foreground.isEmpty() || !trigger.background.isEmpty())
            result << terminal_core::HighlightRule{trigger.match, colorOf(trigger.foreground, colors), colorOf(trigger.background, colors)};
    }
    return result;
}

QString filledIn(const QString& text, const QStringList& captured)
{
    QString result;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const int number = text[i] == u'$' && i + 1 < text.size() ? text[i + 1].digitValue() : -1;
        if (number >= 0) {
            result += captured.value(number);
            ++i;
        } else {
            result += text[i];
        }
    }
    return result;
}

LoginScript::LoginScript(const QJsonValue& steps)
{
    for (const QJsonValue step : steps.toArray())
        steps_ << Step{QRegularExpression(step["expect"].toString()), step["send"].toString(), step["optional"].toBool()};
}

QString LoginScript::problem(const QJsonValue& steps)
{
    return problemOf(steps, u"expect"_s, {u"send"_s}, {u"optional"_s});
}

std::optional<QString> LoginScript::answer(const QString& line, bool lineFinished)
{
    const bool answered = lineAnswered_;
    lineAnswered_ = answered && !lineFinished;
    if (answered)
        return {};
    for (qsizetype i = next_; i < steps_.size(); ++i) {
        if (steps_.at(i).expect.match(line).hasMatch()) {
            next_ = i + 1;
            lineAnswered_ = !lineFinished;
            return steps_.at(i).send;
        }
        if (!steps_.at(i).optional)
            break;
    }
    return {};
}

} // namespace muxora
