#include "ai_ui_tools.hpp"
#include "ai_search.hpp"
#include "ai_targets.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QAccessible>
#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QGuiApplication>
#include <QInputMethodEvent>
#include <QMetaEnum>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSet>
#include <QTimer>
#include <private/qquickwindow_p.h>
#include <algorithm>
#include <chrono>
#include <memory>

using namespace Qt::StringLiterals;
using namespace std::chrono_literals;
using namespace window_system;

namespace muxora {
namespace {

constexpr qsizetype maxValuePreview = 200;
// How long something may take to unfold before one can read it at most.
constexpr auto unfoldTime = 500ms;
constexpr auto unfoldLooks = 50ms;

struct UiRefs {
    QHash<QString, QPointer<QObject>> objects;
    int next = 1;

    void forgetGone() { objects.removeIf([](const auto& entry) { return !entry.value(); }); }

    QString idFor(QObject* object)
    {
        for (const auto& [id, live] : objects.asKeyValueRange())
            if (live == object) return id;
        const QString id = u"e%1"_s.arg(next++);
        objects.insert(id, object);
        return id;
    }
};

// Items find their places when a frame is drawn, and none is while the screen
// is off or the window is covered.
void layOutWindows()
{
    for (QWindow* window : QGuiApplication::topLevelWindows()) {
        if (auto* quick = qobject_cast<QQuickWindow*>(window); quick && quick->isVisible())
            QQuickWindowPrivate::get(quick)->polishItems();
    }
}

QWindow* rootWindow(QObject* object)
{
    const auto* item = qobject_cast<const QQuickItem*>(object);
    QWindow* win = item ? item->window() : qobject_cast<QWindow*>(object);
    while (win && win->transientParent()) win = win->transientParent();
    return win;
}

AiError noControl(const QString& id)
{
    return {u"There is no control \"%1\" on the screen now. ui_read tells what there is."_s.arg(id)};
}

// The text field that a control is or has: a spin box has one inside.
QQuickItem* textItemOf(QObject* control)
{
    const auto isText = [](const QObject* object) { return object && object->inherits("QQuickTextInput"); };
    if (isText(control) || control->inherits("QQuickTextEdit"))
        return qobject_cast<QQuickItem*>(control);
    auto* content = control->property("contentItem").value<QQuickItem*>();
    return isText(content) ? content : nullptr;
}

void signalIfAny(QObject* object, const char* name)
{
    if (object->metaObject()->indexOfSignal(QByteArray(name) + "()") >= 0)
        QMetaObject::invokeMethod(object, name);
}

// Like an input method does it, so that the control takes it for typed.
void typeInto(QQuickItem* field, const QString& text)
{
    QMetaObject::invokeMethod(field, "deselect");
    QInputMethodEvent typed;
    typed.setCommitString(text, -field->property("cursorPosition").toInt(), field->property("length").toInt());
    QCoreApplication::sendEvent(field, &typed);
    signalIfAny(field, "editingFinished");
}

void forbidAiRequest(const QObject* target)
{
    const auto* item = qobject_cast<const QQuickItem*>(target);
    const QWindow* win = item ? item->window() : qobject_cast<const QWindow*>(target);
    if (win && win->objectName() == "AiRequest"_L1)
        throw AiError{u"Only the user can answer Muxora's permission prompt."_s};
}

QString roleName(QAccessible::Role role)
{
    if (role == QAccessible::Client || role == QAccessible::NoRole) return u"group"_s;
    if (role == QAccessible::PageTab) return u"tab"_s;
    const char* key = QMetaEnum::fromType<QAccessible::Role>().valueToKey(role);
    return key ? QString::fromLatin1(key).toLower() : u"group"_s;
}

QString camelAction(const QString& raw)
{
    QStringList parts = raw.split(u' ', Qt::SkipEmptyParts);
    if (parts.isEmpty()) return {};
    parts[0] = parts[0].toLower();
    for (qsizetype i = 1; i < parts.size(); ++i)
        parts[i] = parts[i].left(1).toUpper() + parts[i].mid(1).toLower();
    return parts.join(QString());
}

QStringList actionsOf(QAccessibleInterface* iface)
{
    QStringList list;
    if (QAccessibleActionInterface* act = iface->actionInterface())
        for (const QString& raw : act->actionNames())
            if (const QString name = camelAction(raw); !name.isEmpty()) list << name;
    if (!iface->state().readOnly
        && (iface->editableTextInterface() || iface->role() == QAccessible::EditableText
            || (iface->valueInterface() && iface->role() != QAccessible::ProgressBar)))
        list << u"fill"_s;
    list.removeDuplicates();
    return list;
}

bool isUsualAction(QAccessible::Role r, const QString& a)
{
    using R = QAccessible::Role;
    if (a == "setFocus"_L1) return true;
    if (a == "press"_L1)
        return r == R::Button || r == R::ButtonMenu || r == R::ButtonDropDown || r == R::MenuItem || r == R::PageTab
            || r == R::ListItem || r == R::TreeItem || r == R::Link || r == R::ColumnHeader || r == R::ComboBox
            || r == R::CheckBox || r == R::Switch || r == R::RadioButton;
    if (a == "toggle"_L1) return r == R::CheckBox || r == R::Switch || r == R::RadioButton || r == R::Button;
    if (a == "fill"_L1) return r == R::EditableText || r == R::SpinBox || r == R::Slider;
    return (a == "increase"_L1 || a == "decrease"_L1) && (r == R::SpinBox || r == R::Slider);
}

QString quotePreview(QString text)
{
    text.replace(u"\r\n"_s, u" "_s).replace(u'\n', u' ').replace(u'\r', u' ');
    if (text.size() > maxValuePreview) text = text.left(maxValuePreview) + u'…';
    return u'"' + text.replace(u'\\', u"\\\\"_s).replace(u'"', u"\\\""_s) + u'"';
}

QString readName(QAccessibleInterface* iface)
{
    const QString name = iface->text(QAccessible::Name).trimmed();
    return (name.isEmpty() && iface->state().passwordEdit) ? iface->text(QAccessible::Description).trimmed() : name;
}

QString readValue(QAccessibleInterface* iface)
{
    const QAccessible::Role r = iface->role();
    if (r == QAccessible::Terminal || r == QAccessible::Document) return {};
    if (iface->state().passwordEdit)
        return iface->text(QAccessible::Value).isEmpty() ? QString() : u"(hidden)"_s;
    QString val = iface->text(QAccessible::Value);
    if (val.isEmpty() && (r == QAccessible::ComboBox || r == QAccessible::SpinBox || r == QAccessible::StaticText))
        if (const QString desc = iface->text(QAccessible::Description); !desc.isEmpty() && desc != iface->text(QAccessible::Name))
            val = desc;
    if (val.isEmpty())
        if (QAccessibleValueInterface* v = iface->valueInterface()) val = QString::number(v->currentValue().toDouble());
    return val;
}

bool isLeafRole(QAccessible::Role r)
{
    using R = QAccessible::Role;
    return r == R::Document || r == R::Button || r == R::ButtonMenu || r == R::ButtonDropDown || r == R::CheckBox
        || r == R::Switch || r == R::RadioButton || r == R::ComboBox || r == R::SpinBox || r == R::Slider
        || r == R::ProgressBar || r == R::StaticText || r == R::Heading;
}

struct Node {
    QString id, line;
    QVector<Node> children;
};

QString formatControl(UiRefs& refs, QAccessibleInterface* iface, const QStringList& actions)
{
    const QAccessible::Role r = iface->role();
    const QAccessible::State st = iface->state();
    const QString name = readName(iface);
    const QString val = readValue(iface);
    QStringList states;
    if (st.checked) states << u"checked"_s;
    if (st.selected) states << u"selected"_s;
    if (st.disabled) states << u"disabled"_s;
    if (st.expandable || st.expanded || st.collapsed) states << (st.expanded ? u"expanded"_s : u"collapsed"_s);
    if (st.focused) states << u"focused"_s;
    if (st.readOnly && r == QAccessible::EditableText) states << u"readonly"_s;
    if (st.passwordEdit) states << u"password"_s;
    for (const QString& a : actions)
        if (!isUsualAction(r, a)) states << a;
    QString line = refs.idFor(iface->object()) + u' ' + roleName(r);
    if (!name.isEmpty()) line += u' ' + quotePreview(name);
    if (!val.isEmpty()) line += st.passwordEdit ? u" = (hidden)"_s : u" = "_s + quotePreview(val);
    if (!states.isEmpty()) line += u" ["_s + states.join(u", "_s) + u']';
    if (r == QAccessible::Terminal) line += u" (use terminal_read)"_s;
    return line;
}

QVector<Node> collectNodes(UiRefs& refs, QAccessibleInterface* iface, QSet<const QObject*>& visited)
{
    if (!iface || !iface->isValid() || iface->state().invisible) return {};
    QObject* obj = iface->object();
    if (!obj || visited.contains(obj)) return {};
    visited.insert(obj);

    const QAccessible::Role r = iface->role();
    const QStringList actions = actionsOf(iface);
    if (r == QAccessible::Separator || r == QAccessible::ScrollBar || r == QAccessible::ToolTip
        || r == QAccessible::Cursor || r == QAccessible::Caret
        || ((r == QAccessible::Graphic || r == QAccessible::Indicator) && actions.isEmpty()))
        return {};

    QVector<Node> children;
    if (!isLeafRole(r))
        for (int i = 0, n = iface->childCount(); i < n; ++i) children += collectNodes(refs, iface->child(i), visited);

    const bool acts = std::ranges::any_of(actions, [](const QString& a) { return a != "setFocus"_L1; })
        || r == QAccessible::EditableText || r == QAccessible::Terminal || r == QAccessible::Document;
    const bool structural = !children.isEmpty() && (r == QAccessible::PopupMenu || r == QAccessible::Dialog || r == QAccessible::AlertMessage);
    if (!acts && !structural && readName(iface).isEmpty() && readValue(iface).isEmpty())
        return children;
    return {{refs.idFor(obj), formatControl(refs, iface, actions), std::move(children)}};
}

const Node* findById(const QVector<Node>& nodes, const QString& id)
{
    for (const Node& n : nodes) {
        if (n.id == id) return &n;
        if (const Node* hit = findById(n.children, id)) return hit;
    }
    return nullptr;
}

QVector<Node> filterNodes(const QVector<Node>& nodes, const QStringList& words, bool all)
{
    QVector<Node> out;
    for (const Node& n : nodes) {
        QVector<Node> kept = filterNodes(n.children, words, all);
        const auto has = [&](const QString& w) { return n.line.contains(w, Qt::CaseInsensitive); };
        if ((all ? std::ranges::all_of(words, has) : std::ranges::any_of(words, has)) || !kept.isEmpty())
            out.append({n.id, n.line, std::move(kept)});
    }
    return out;
}

void readUi(UiRefs& refs, WindowManager& windows, const QuickWorkspace& workspace, const AiCall& call, AiAnswer& answer)
{
    const CommandContext target = targetOf(call, windows);
    QQuickWindow* mainWindow = workspace.window(target.window);
    if (!mainWindow) throw AiError{u"No window is open."_s};

    QAccessible::setActive(true);
    refs.forgetGone();
    QSet<const QObject*> visited;
    QVector<Node> roots;
    const auto addWindow = [&](QWindow* win) {
        if (QAccessibleInterface* iface = QAccessible::queryAccessibleInterface(win))
            for (int i = 0, n = iface->childCount(); i < n; ++i) roots += collectNodes(refs, iface->child(i), visited);
    };

    const QString under = call.arguments["under"_L1].toString().trimmed();
    if (auto* subWin = under.isEmpty() ? nullptr : qobject_cast<QWindow*>(refs.objects.value(under)); subWin && subWin->isVisible()) {
        addWindow(subWin);
    } else {
        addWindow(mainWindow);
        for (QWindow* top : QGuiApplication::topLevelWindows())
            if (top && top != mainWindow && top->isVisible() && top->type() != Qt::ToolTip && rootWindow(top) == mainWindow)
                addWindow(top);
        if (!under.isEmpty()) {
            const Node* sub = findById(roots, under);
            if (!sub) throw noControl(under);
            roots = {*sub};
        }
    }

    bool matchedAll = true;
    const QStringList words = searchWords(call.arguments["query"_L1].toString());
    if (!words.isEmpty()) {
        QVector<Node> filtered = filterNodes(roots, words, true);
        if (filtered.isEmpty()) { matchedAll = false; filtered = filterNodes(roots, words, false); }
        roots = std::move(filtered);
    }

    QString text;
    int total = 0, included = 0;
    const auto emitLines = [&](auto&& self, const QVector<Node>& nodes, int depth) -> void {
        for (const Node& n : nodes) {
            ++total;
            const QString line = QString(depth * 2, u' ') + n.line;
            if (included == total - 1 && (text.isEmpty() || text.size() + 1 + line.size() <= mostAiText)) {
                text += (text.isEmpty() ? QString() : u"\n"_s) + line;
                ++included;
            }
            self(self, n.children, depth + 1);
        }
    };
    emitLines(emitLines, roots, 0);

    QJsonObject facts{{u"window"_s, shortId(target.window)}, {u"title"_s, windows.windowCaption(target.window)}};
    if (!matchedAll) facts.insert("note"_L1, total > 0 ? notAllWords : u"Nothing has any of these words. Names are in the language of the interface."_s);
    if (included < total)
        facts.insert("left_out"_L1, u"%1 controls omitted. Pass \"under\" or \"query\"."_s.arg(total - included));
    answer.give(facts, text);
}

// What opens is there before ui_read would find anything in it.
bool showsSomething(QAccessibleInterface* iface)
{
    UiRefs none;
    QSet<const QObject*> visited;
    for (int i = 0, n = iface->childCount(); i < n; ++i)
        if (!collectNodes(none, iface->child(i), visited).isEmpty()) return true;
    return false;
}

// A dialog has just opened and is still clear, so reading would miss it.
bool dialogUnfolds()
{
    return std::ranges::any_of(QGuiApplication::topLevelWindows(), [](QWindow* top) {
        if (!top->isVisible() || top->modality() == Qt::NonModal) return false;
        QAccessibleInterface* iface = QAccessible::queryAccessibleInterface(top);
        return iface && !showsSomething(iface);
    });
}

void readOpenedUi(UiRefs& refs, WindowManager& windows, const QuickWorkspace& workspace, const AiCall& call, AiAnswer& answer)
{
    QAccessible::setActive(true);
    layOutWindows();
    if (!dialogUnfolds()) return readUi(refs, windows, workspace, call, answer);
    auto* look = new QTimer(&answer);
    QObject::connect(look, &QTimer::timeout, &answer, [&, look, call, opening = QDeadlineTimer(unfoldTime)] {
        layOutWindows();
        if (dialogUnfolds() && !opening.hasExpired()) return;
        look->stop();
        try {
            readUi(refs, windows, workspace, call, answer);
        } catch (const AiError& error) {
            answer.fail(error.text);
        }
    });
    look->start(unfoldLooks);
}

QHash<QObject*, QPair<QString, QString>> visibleSurfaces()
{
    layOutWindows();
    QHash<QObject*, QPair<QString, QString>> found;
    const auto walk = [&](auto&& self, QAccessibleInterface* iface) -> void {
        if (!iface || !iface->isValid() || iface->state().invisible || !iface->object()) return;
        const QAccessible::Role r = iface->role();
        if ((r == QAccessible::PopupMenu || r == QAccessible::Dialog || r == QAccessible::AlertMessage) && showsSomething(iface))
            found.insert(iface->object(), {roleName(r), iface->text(QAccessible::Name).trimmed()});
        if (!isLeafRole(r))
            for (int i = 0, n = iface->childCount(); i < n; ++i) self(self, iface->child(i));
    };
    for (QWindow* top : QGuiApplication::topLevelWindows()) {
        if (!top || !top->isVisible() || top->type() == Qt::ToolTip) continue;
        QAccessibleInterface* winIface = QAccessible::queryAccessibleInterface(top);
        if (!winIface) continue;
        const qsizetype before = found.size();
        walk(walk, winIface);
        if (found.size() == before && showsSomething(winIface))
            found.insert(top, {roleName(winIface->role()), top->title().trimmed()});
    }
    return found;
}

void performAction(QAccessibleInterface* iface, const QString& action, const QJsonObject& arguments)
{
    const QStringList supported = actionsOf(iface);
    if (!supported.contains(action))
        throw AiError{u"This %1 does not support \"%2\". Supported: %3."_s
                          .arg(roleName(iface->role()), action, supported.isEmpty() ? u"none"_s : supported.join(u", "_s))};
    if (iface->state().disabled) throw AiError{u"This control is disabled right now."_s};

    if (action == "fill"_L1) {
        if (!arguments.contains("text"_L1)) throw AiError{u"\"fill\" needs the \"text\" argument."_s};
        const QString text = arguments["text"_L1].toString();
        if (QQuickItem* field = textItemOf(iface->object())) return typeInto(field, text);
        if (QAccessibleValueInterface* valIface = iface->valueInterface()) {
            bool ok = false;
            const double number = text.toDouble(&ok);
            if (!ok) throw AiError{u"\"%1\" is not a number."_s.arg(text)};
            valIface->setCurrentValue(number);
            return signalIfAny(iface->object(), "moved");
        }
        return iface->setText(QAccessible::Value, text);
    }

    if (QAccessibleActionInterface* act = iface->actionInterface())
        for (const QString& raw : act->actionNames())
            if (camelAction(raw) == action) return act->doAction(raw);
}

void actOnUi(UiRefs& refs, const AiCall& call, AiAnswer& answer)
{
    QAccessible::setActive(true);
    const QString id = call.arguments["id"_L1].toString().trimmed();
    const QString action = call.arguments.contains("action"_L1) ? call.arguments["action"_L1].toString() : u"press"_s;

    QObject* target = refs.objects.value(id);
    if (!target) throw noControl(id);
    forbidAiRequest(target);

    QAccessibleInterface* iface = QAccessible::queryAccessibleInterface(target);
    if (!iface || !iface->isValid() || iface->state().invisible)
        throw noControl(id);

    const auto before = visibleSurfaces();
    const QPointer<QObject> watched(target);
    performAction(iface, action, call.arguments);

    // What a press opens is there only once it has unfolded.
    const QDeadlineTimer opening(action == "press"_L1 || action == "showMenu"_L1 ? unfoldTime : 0ms);
    auto* look = new QTimer(&answer);
    QObject::connect(look, &QTimer::timeout, &answer, [&refs, &answer, look, opening, id, action, watched, before] {
        QJsonArray opened;
        for (const auto& [obj, info] : visibleSurfaces().asKeyValueRange()) {
            if (before.contains(obj)) continue;
            QJsonObject entry{{u"id"_s, refs.idFor(obj)}, {u"role"_s, info.first}};
            if (!info.second.isEmpty()) entry.insert("title"_L1, info.second);
            opened.append(entry);
        }
        if (opened.isEmpty() && !opening.hasExpired()) return;
        look->stop();
        QJsonObject result{{u"id"_s, id}, {u"action"_s, action}};
        QAccessibleInterface* after = watched ? QAccessible::queryAccessibleInterface(watched) : nullptr;
        result.insert("control"_L1, (after && after->isValid() && !after->state().invisible)
                                        ? formatControl(refs, after, actionsOf(after))
                                        : u"%1 (gone now)"_s.arg(id));
        if (!opened.isEmpty()) result.insert("opened"_L1, opened);
        answer.give(result);
    });
    look->start(unfoldLooks);
}

} // namespace

void addUiTools(AiAccess& access, WindowManager& windows, const QuickWorkspace& workspace)
{
    const auto refs = std::make_shared<UiRefs>();
    access.addTool(u"ui_read"_s, AiPermission::SeeWindows, QCoreApplication::translate("Muxora", "read the controls of a window"), [refs, &windows, &workspace](const AiCall& call, AiAnswer& answer) {
        readOpenedUi(*refs, windows, workspace, call, answer);
    });
    access.addTool(
        u"ui_act"_s,
        AiPermission::Control,
        QCoreApplication::translate("Muxora", "use a control in a window"),
        [refs](const AiCall& call, AiAnswer& answer) { actOnUi(*refs, call, answer); },
        [refs](const AiCall&, QJsonObject& arguments) {
            QAccessible::setActive(true);
            QObject* target = refs->objects.value(arguments["id"_L1].toString().trimmed());
            if (!target) return;
            forbidAiRequest(target);
            QAccessibleInterface* iface = QAccessible::queryAccessibleInterface(target);
            if (!iface || !iface->isValid()) return;
            const QString name = readName(iface);
            const QString role = roleName(iface->role());
            arguments.insert("control"_L1, name.isEmpty() ? role : role + u' ' + quotePreview(name));
        });
}

} // namespace muxora
