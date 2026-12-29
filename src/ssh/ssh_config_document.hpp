#pragma once

#include <QHash>
#include <QMap>
#include <QStringList>

namespace muxora::ssh {

enum class Kind { Blank, Comment, Option, Host, Match, Include };

struct Token {
    QString text;
    qsizetype start, end;
};

struct Line {
    QByteArray raw, indent, keyword, separator, comment;
    QByteArray key; // Lower case.
    QList<Token> args;
    bool openQuote = false; // One that does not end, so ssh refuses the line.
    Kind kind = Kind::Blank;
    qsizetype block = -1; // Header line, or global.
    bool header() const { return kind == Kind::Host || kind == Kind::Match; }
    QByteArray value() const;
};

struct Document {
    QList<Line> lines;
    QByteArray newline = "\n";
    bool bom = false;
    bool finalNewline = false;

    static Document parse(const QByteArray& bytes);
    QByteArray toText() const;
    QStringList aliases() const; // Names that stand for one host.
};

struct Documents {
    QString root;
    QMap<QString, Document> files;
    QMap<QString, QStringList> includes; // Pattern as written -> files in expansion order.
    QStringList watched, unreadable, aliases;
    QHash<QString, QStringList> aliasFiles; // Exact host name -> files defining it, in read order.
    QMap<QString, QString> targets; // Resolved at read time. Missing root has no entry.

    QString includePath(const QString& pattern) const;
    static Documents read(const QString& path);
};

} // namespace muxora::ssh
