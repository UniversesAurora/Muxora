#include "clipboard_service.hpp"

#include <QClipboard>
#include <QCoreApplication>
#include <QGuiApplication>

namespace muxora {
namespace {

lua_runtime::ScriptResult failure(QString message) { return {false, {}, std::move(message)}; }

bool exceedsByteLimit(const QString &text, int maximumBytes) {
    return text.size() > maximumBytes ||
           (text.size() > maximumBytes / 3 && text.toUtf8().size() > maximumBytes);
}

} // namespace

lua_runtime::ScriptResult invokeClipboardService(const QString &method, const QVariantList &args, int maximumBytes) {
    if (method == QStringLiteral("clipboard.text")) {
        const QString value = QGuiApplication::clipboard()->text();
        if (exceedsByteLimit(value, maximumBytes))
            return failure(QCoreApplication::translate("Muxora", "Clipboard text exceeds the transfer byte limit."));
        return {true, {value}, {}};
    }
    if (method == QStringLiteral("clipboard.set_text")) {
        if (args.isEmpty() || args[0].metaType().id() != QMetaType::QString)
            return failure(QCoreApplication::translate("Muxora", "Clipboard text must be a string."));
        const QString value = args[0].toString();
        if (exceedsByteLimit(value, maximumBytes))
            return failure(QCoreApplication::translate("Muxora", "Clipboard text exceeds the transfer byte limit."));
        QGuiApplication::clipboard()->setText(value);
        return {true, {true}, {}};
    }
    return failure(QCoreApplication::translate("Muxora", "Unknown script service: %1").arg(method));
}

} // namespace muxora
