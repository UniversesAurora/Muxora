// SPDX-License-Identifier: MIT
#pragma once

#include "common/watched_files.hpp"

#include <terminal_core/input.hpp>

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <functional>
#include <optional>

namespace muxora {

// Text that the user sends to terminals again and again.
struct Snippet {
    QString name;
    QString text;
    QString folder;
    QString description;
    bool enter = true;
    QStringList hosts; // Empty: shown for every terminal.

    // What tells it from others of the same name.
    [[nodiscard]] QString path() const { return folder.isEmpty() ? name : folder + u'/' + name; }

    friend bool operator==(const Snippet&, const Snippet&) = default;
};

struct SnippetPlaceholder {
    QString name;
    QString defaultValue;

    friend bool operator==(const SnippetPlaceholder&, const SnippetPlaceholder&) = default;
};

// What `${name}` and `${name:default}` stand for is filled in, `$$` is a `$`.
// A name has letters, digits, spaces, `_` and `-`, and begins with no digit or
// space. Whatever else shells know, such as `$HOME`, `$(date)`, `${VAR%.*}` or
// `${VAR:-x}`, stays as it is, and so does what is filled in.

// What the user has to be asked for, each once and in this order. Not among
// them: `clipboard`, `selection`, `host` and `cwd`, which are known.
[[nodiscard]] QList<SnippetPlaceholder> snippetPlaceholders(QStringView text);

// Those without a value get their default.
[[nodiscard]] QString expandSnippet(QStringView text, const QHash<QString, QString>& values);

// A snippet without a name that sends what has been typed: without what was
// taken back again, and with nothing to fill in. None if that had keys that are
// not text, such as arrows or Tab.
[[nodiscard]] std::optional<Snippet> snippetOfInput(const QList<terminal_core::TypedInput>& input);

// The snippets in User/snippets.json. Kept up to date with the file, which the
// user may edit: comments, layout and unknown fields stay. Entries with
// mistakes are left out. When the file as a whole is broken, the snippets stay
// as they were last. What fails leaves the file as it was and says why in
// `error`.
class SnippetStore final : public QObject {
    Q_OBJECT

public:
    explicit SnippetStore(const QString& userDirectory, QObject* parent = nullptr);

    [[nodiscard]] const QString& path() const { return path_; }
    [[nodiscard]] const QList<Snippet>& snippets() const { return snippets_; }
    // Those for a terminal that goes by any of these names.
    [[nodiscard]] QList<Snippet> forHost(const QStringList& names) const;
    [[nodiscard]] const QStringList& problems() const { return problems_; }

    // Snippets need a name and text.
    bool add(const Snippet& snippet, QString* error);
    // `before` is one of snippets(), unless someone else changed it meanwhile.
    bool replace(const Snippet& before, const Snippet& after, QString* error);
    bool remove(const Snippet& snippet, QString* error);

signals:
    void changed();

private:
    void refresh();
    void read();
    // The index of the snippet in the file, or -1 with an error.
    [[nodiscard]] qsizetype find(const Snippet& snippet, QString* error) const;
    bool write(const std::function<std::optional<QString>(const QString& text)>& edited, QString* error);

    QString path_;
    QList<Snippet> snippets_;
    QList<qsizetype> indexes_; // Of each snippet in the file.
    QStringList problems_;
    QByteArray bytes_; // Of the file, to notice that someone else changed it.
    WatchedFiles watched_;
};

} // namespace muxora
