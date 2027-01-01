#include <window_system/key_sequence.hpp>

#include <QRegularExpression>

namespace window_system {

QKeySequence parseKeySequence(QString input)
{
    input = input.trimmed();
    if (input.count(QRegularExpression(QStringLiteral("(?<!\\+),"))) >= 4)
        return {};
    if (!input.contains(", ") && input.contains(QRegularExpression("\\s"))) {
        const auto strokes = input.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
        if (strokes.size() > 4)
            return {};
        input = strokes.join(", ");
    }
    input.replace(QRegularExpression("\\b(?:cmd|win)\\+", QRegularExpression::CaseInsensitiveOption),
                  "Meta+");
    // Qt's own long names of these have a space.
    input.replace(QRegularExpression("\\bpageup\\b", QRegularExpression::CaseInsensitiveOption), "pgup");
    input.replace(QRegularExpression("\\bpagedown\\b", QRegularExpression::CaseInsensitiveOption), "pgdown");
    const auto key = QKeySequence::fromString(input, QKeySequence::PortableText);
    for (int i = 0; i < key.count(); ++i) {
        const auto value = key[i].key();
        if (value == Qt::Key_unknown || value == 0 || value == Qt::Key_Control || value == Qt::Key_Shift ||
            value == Qt::Key_Alt || value == Qt::Key_Meta || value == Qt::Key_AltGr)
            return {};
    }
    return key;
}

} // namespace window_system
