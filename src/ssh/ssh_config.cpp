#include "ssh_config.hpp"

#include "common/answer.hpp"
#include "shell_command.hpp"
#include "common/socket.hpp"
#include "ssh_config_document.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QHostAddress>
#include <QNetworkInterface>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSet>
#include <QSysInfo>
#include <QThreadPool>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

constexpr int stopCheckMs = 100;

// Older names of options.
const QMap<QByteArray, QByteArray> renamed{
    {"challengeresponseauthentication", "kbdinteractiveauthentication"},
    {"skeyauthentication", "kbdinteractiveauthentication"},
    {"dsaauthentication", "pubkeyauthentication"},
    {"pubkeyacceptedkeytypes", "pubkeyacceptedalgorithms"},
    {"globalknownhostsfile2", "globalknownhostsfile"},
    {"userknownhostsfile2", "userknownhostsfile"},
    {"identityfile2", "identityfile"},
};
const QSet<QByteArray> addsUp{"identityfile", "certificatefile", "localforward", "remoteforward", "dynamicforward", "sendenv"};

// With * and ?, which are all that ssh knows.
bool matches(const QString& text, const QString& pattern, Qt::CaseSensitivity sensitivity)
{
    QString expression = QRegularExpression::escape(pattern);
    expression.replace(u"\\*"_s, u".*"_s).replace(u"\\?"_s, u"."_s);
    auto options = QRegularExpression::DotMatchesEverythingOption | QRegularExpression::PatternOptions();
    if (sensitivity == Qt::CaseInsensitive)
        options |= QRegularExpression::CaseInsensitiveOption;
    return QRegularExpression(QRegularExpression::anchoredPattern(expression), options).match(text).hasMatch();
}

// One that is negated and matches outweighs all others.
bool matchesAny(const QString& text, const QStringList& patterns, Qt::CaseSensitivity sensitivity)
{
    bool found = false;
    for (const QString& pattern : patterns) {
        if (pattern.startsWith(u'!')) {
            if (matches(text, pattern.mid(1), sensitivity))
                return false;
        } else {
            found = found || matches(text, pattern, sensitivity);
        }
    }
    return found;
}

bool onNetwork(const QString& list)
{
    const auto addresses = QNetworkInterface::allAddresses();
    for (const QString& cidr : list.split(u',')) {
        const auto subnet = QHostAddress::parseSubnet(cidr);
        for (const auto& address : addresses) {
            if (address.isInSubnet(subnet))
                return true;
        }
    }
    return false;
}

// With the values of ${VARIABLES}.
QString withVariables(QString text)
{
    static const QRegularExpression variable(u"\\$\\{([^}]+)\\}"_s);
    for (auto match = variable.match(text); match.hasMatch(); match = variable.match(text, match.capturedStart()))
        text.replace(match.capturedStart(), match.capturedLength(), qEnvironmentVariable(match.captured(1).toUtf8()));
    return text;
}

bool succeeds(QProcess& process, const std::stop_token& stop)
{
    process.setStandardInputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    process.start();
    if (!process.waitForStarted())
        return false;
    while (!process.waitForFinished(stopCheckMs) && process.state() != QProcess::NotRunning) {
        if (stop.stop_requested()) {
            process.kill();
            process.waitForFinished();
            return false;
        }
    }
    return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
}

} // namespace

class SshConfig::Reader {
public:
    Reader(SshConfig& config, const std::stop_token& stop, Lookup lookup)
        : config_(config), stop_(stop), lookup_(lookup) {}

    void read(const QList<ssh::Documents>& files)
    {
        for (const ssh::Documents& documents : files) {
            bool applies = true;
            read(documents, documents.root, applies);
        }
        nameHost();
    }

    void read(const ssh::Document& directives)
    {
        for (const ssh::Line& line : directives.lines) {
            if (line.kind == ssh::Kind::Option && !line.args.isEmpty())
                add(line);
        }
    }

    // Once more, for what only applies when the first time is over.
    void finish(const QList<ssh::Documents>& files)
    {
        const QString mode = config_.value("canonicalizehostname").toLower();
        const bool always = mode == "always"_L1;
        const bool enabled = always || mode == "yes"_L1;
        const QHostAddress address(config_.host_);
        if (!address.isNull())
            config_.host_ = address.toString();
        else {
            config_.host_ = config_.host_.toLower();
            const auto proxy = [&](const char* key) {
                const auto value = config_.value(key);
                return !value.isEmpty() && value != "none"_L1;
            };
            const auto& target = config_.target_;
            const bool throughProxy = target.jumps ? !target.jumps->isEmpty() : proxy("proxycommand") || proxy("proxyjump");
            const bool direct = target.proxy.isEmpty() && !throughProxy;
            if (enabled && (always || direct))
                canonicalize(direct);
        }
        if ((!wantsFinal_ && !enabled) || config_.host_.isEmpty() || stop_.stop_requested())
            return;
        final_ = true;
        read(files);
    }

private:
    void canonicalize(bool direct)
    {
        QString& host = config_.host_;
        const auto rules = config_.words("canonicalizepermittedcnames");
        const auto resolve = [&](QString name) {
            if (stop_.stop_requested())
                return false;
            auto answer = std::make_shared<Answer<QString>>();
            QThreadPool::globalInstance()->start([answer, name, lookup = lookup_] { answer->give(lookup(name)); });
            const auto cname = answer->wait(stop_);
            if (!cname || cname->isNull() || stop_.stop_requested())
                return false;
            if (name.endsWith(u'.'))
                name.chop(1);
            host = name;
            for (const auto& rule : rules) {
                if (rule.contains(u':')
                    && matchesAny(name, rule.section(u':', 0, 0).split(u','), Qt::CaseInsensitive)
                    && matchesAny(*cname, rule.section(u':', 1).split(u','), Qt::CaseInsensitive)) {
                    host = *cname;
                    break;
                }
            }
            return true;
        };
        const auto dots = config_.value("canonicalizemaxdots");
        const bool anchored = host.endsWith(u'.');
        if (anchored || host.count(u'.') <= (dots.isEmpty() ? 1 : dots.toInt())) {
            if (anchored) {
                if (resolve(host))
                    return;
            } else {
                for (const auto& domain : config_.words("canonicaldomains")) {
                    if (domain.toLower() == "none"_L1)
                        break;
                    if (resolve(host + u'.' + domain.toLower() + u'.'))
                        return;
                }
            }
            if (!config_.enabled("canonicalizefallbacklocal", true)) {
                host.clear();
                return;
            }
        }
        if (!rules.isEmpty() && rules.first().toLower() != "none"_L1 && !resolve(host) && direct)
            host.clear();
    }

    void read(const ssh::Documents& documents, const QString& file, bool& applies)
    {
        // ssh ends with an error when files include each other.
        if (reading_.contains(file))
            return;
        reading_.insert(file);
        for (const ssh::Line& line : documents.files.value(file).lines) {
            if (line.kind == ssh::Kind::Host) {
                QStringList patterns;
                for (const ssh::Token& arg : line.args)
                    patterns << arg.text;
                applies = matchesAny(final_ ? config_.host_ : config_.target_.host, patterns, Qt::CaseSensitive);
            } else if (line.kind == ssh::Kind::Match) {
                applies = match(line.args);
            } else if (line.kind == ssh::Kind::Include && applies) {
                for (const ssh::Token& arg : line.args) {
                    for (const QString& included : documents.includes.value(arg.text)) {
                        bool within = true;
                        read(documents, included, within);
                    }
                }
            } else if (line.kind == ssh::Kind::Option && applies && !line.args.isEmpty()) {
                add(line);
            }
        }
        reading_.remove(file);
    }

    void add(const ssh::Line& line)
    {
        const QByteArray option = renamed.value(line.key, line.key);
        QStringList words;
        for (const ssh::Token& arg : line.args)
            words << arg.text;
        QList<QStringList>& values = config_.options_[option];
        if (values.isEmpty() || (addsUp.contains(option) && !values.contains(words)))
            values << words;
        // Either of them says how to get there.
        if (option == "proxyjump" || option == "proxycommand") {
            QList<QStringList>& other = config_.options_[option == "proxyjump" ? "proxycommand" : "proxyjump"];
            if (other.isEmpty())
                other << QStringList(u"none"_s);
        }
    }

    bool match(const QList<ssh::Token>& args)
    {
        QStringList words;
        for (const ssh::Token& arg : args)
            words << arg.text;
        bool result = !words.isEmpty();
        while (!words.isEmpty()) {
            QString criterion = words.takeFirst();
            const bool negated = criterion.startsWith(u'!');
            if (negated)
                criterion.remove(0, 1);
            QString value;
            const auto equals = criterion.indexOf(u'=');
            if (equals >= 0) {
                value = criterion.mid(equals + 1);
                criterion.truncate(equals);
            }
            criterion = criterion.toLower();
            const auto isAny = [&](const QString& text, Qt::CaseSensitivity sensitivity = Qt::CaseSensitive) {
                return matchesAny(text, value.split(u','), sensitivity);
            };
            bool holds = false;
            if (criterion == "all"_L1) {
                holds = true;
            } else if (criterion == "final"_L1 || criterion == "canonical"_L1) {
                wantsFinal_ = wantsFinal_ || criterion == "final"_L1;
                holds = final_;
            } else {
                if (equals < 0 && !words.isEmpty())
                    value = words.takeFirst();
                nameHost();
                if (criterion == "host"_L1)
                    holds = isAny(config_.host_, Qt::CaseInsensitive);
                else if (criterion == "originalhost"_L1)
                    holds = isAny(config_.target_.host, Qt::CaseInsensitive);
                else if (criterion == "user"_L1)
                    holds = isAny(config_.user());
                else if (criterion == "localuser"_L1)
                    holds = isAny(SshConfig::localUser());
                else if (criterion == "tagged"_L1)
                    holds = isAny(config_.value("tag"));
                else if (criterion == "sessiontype"_L1)
                    holds = isAny(u"shell"_s);
                else if (criterion == "localnetwork"_L1)
                    holds = result && onNetwork(value);
                else if (criterion == "exec"_L1) {
                    QProcess process; // In the shell of the user, like ssh.
                    runInShell(process, config_.expand(value));
                    process.setStandardOutputFile(QProcess::nullDevice());
                    holds = result && succeeds(process, stop_); // Not for nothing.
                } else
                    result = false; // Something new. Not even its opposite is known to hold.
            }
            result = result && holds != negated;
        }
        return result;
    }

    void nameHost()
    {
        if (final_)
            return;
        const QString named = config_.value("hostname");
        config_.host_ = config_.target_.host;
        if (!named.isEmpty())
            config_.host_ = config_.expand(named);
    }

    SshConfig& config_;
    std::stop_token stop_;
    Lookup lookup_;
    QSet<QString> reading_;
    bool wantsFinal_ = false;
    bool final_ = false;
};

QString SshConfig::systemDirectory()
{
#ifdef Q_OS_WIN
    return QDir::fromNativeSeparators(qEnvironmentVariable("ProgramData")) + u"/ssh"_s;
#else
    return u"/etc/ssh"_s;
#endif
}

QString SshConfig::userDirectory()
{
    return QDir::homePath() + u"/.ssh"_s;
}

QString SshConfig::localUser()
{
    return qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER"));
}

QByteArray SshConfig::canonicalOption(const QByteArray& keyword)
{
    const QByteArray lower = keyword.toLower();
    return renamed.value(lower, lower);
}

bool SshConfig::isMultiValueOption(const QByteArray& keyword)
{
    return addsUp.contains(canonicalOption(keyword));
}

SshConfig SshConfig::resolve(const SshTarget& target, const std::stop_token& stop, Lookup lookup)
{
    SshConfig config;
    config.target_ = target;
    if (!target.user.isEmpty())
        config.options_["user"] = {{target.user}};
    if (target.port > 0)
        config.options_["port"] = {{QString::number(target.port)}};
    QList<ssh::Documents> files;
    if (target.directory.isEmpty())
        files = {ssh::Documents::read(userDirectory() + u"/config"_s), ssh::Documents::read(systemDirectory() + u"/ssh_config"_s)};
    else
        files = {ssh::Documents::read(target.directory + u"/config"_s)};
    for (const ssh::Documents& documents : files)
        config.unreadable_ << documents.unreadable;
    Reader reader(config, stop, lookup ? lookup : canonicalName);
    for (const QString& directive : target.options)
        reader.read(ssh::Document::parse(directive.toUtf8()));
    reader.read(files);
    reader.finish(files);
    return config;
}

QString SshConfig::user() const
{
    const QString user = value("user");
    return user.isEmpty() ? localUser() : user;
}

int SshConfig::port() const
{
    const int port = value("port").toInt();
    return port > 0 ? port : 22;
}

bool SshConfig::enabled(const QByteArray& option, bool usual) const
{
    const QString text = value(option).toLower();
    if (text == "yes"_L1 || text == "true"_L1)
        return true;
    if (text == "no"_L1 || text == "false"_L1)
        return false;
    return usual;
}

int SshConfig::duration(const QString& text, int usual)
{
    static const QRegularExpression format(u"^(?:(\\d+)w)?(?:(\\d+)d)?(?:(\\d+)h)?(?:(\\d+)m)?(?:(\\d+)s?)?$"_s,
                                           QRegularExpression::CaseInsensitiveOption);
    const auto match = format.match(text);
    if (text.isEmpty() || !match.hasMatch())
        return usual;
    constexpr int units[] = {7 * 24 * 3600, 24 * 3600, 3600, 60, 1};
    int result = 0;
    for (int i = 0; i < 5; ++i)
        result += match.captured(i + 1).toInt() * units[i];
    return result;
}

QString SshConfig::expand(const QString& text, const QMap<QChar, QString>& more) const
{
    if (!text.contains(u'%'))
        return text;
    const QString computer = QSysInfo::machineHostName();
    const QString jump = value("proxyjump") == "none"_L1 ? QString() : value("proxyjump");
    QString result;
    for (qsizetype i = 0; i < text.size(); ++i) {
        if (text[i] != u'%' || i + 1 == text.size()) {
            result += text[i];
            continue;
        }
        switch (const QChar token = text[++i]; token.unicode()) {
        case u'%': result += u'%'; break;
        case u'h': result += host_; break;
        case u'n': result += target_.host; break;
        case u'k': result += value("hostkeyalias").isEmpty() ? target_.host : value("hostkeyalias"); break;
        case u'p': result += QString::number(port()); break;
        case u'r': result += user(); break;
        case u'u': result += localUser(); break;
        case u'd': result += QDir::homePath(); break;
        case u'l': result += computer; break;
        case u'L': result += computer.section(u'.', 0, 0); break;
        case u'j': result += jump; break;
        case u'C':
            result += QString::fromLatin1(QCryptographicHash::hash(
                (computer + host_ + QString::number(port()) + user() + jump).toUtf8(), QCryptographicHash::Sha1).toHex());
            break;
        default: result += more.value(token, u'%' + QString(token));
        }
    }
    return result;
}

std::optional<QByteArray> SshConfig::outputOf(const char* keyword, const QMap<QChar, QString>& tokens, const std::stop_token& stop) const
{
    QStringList words = QProcess::splitCommand(value(keyword));
    for (QString& word : words)
        word = expand(withVariables(word), tokens);
    QProcess process;
    process.setProgram(words.takeFirst());
    process.setArguments(words);
    if (!succeeds(process, stop))
        return std::nullopt;
    return process.readAllStandardOutput();
}

QString SshConfig::remoteCommand() const
{
    const QString command = value("remotecommand");
    return command == "none"_L1 ? QString() : expand(command);
}

QStringList SshConfig::environment() const
{
    QStringList patterns;
    for (const QStringList& words : lines("sendenv")) {
        for (const QString& word : words) {
            if (word.startsWith(u'-')) // Takes back what was named before.
                patterns.removeIf([&](const QString& pattern) { return matches(pattern, word.mid(1), Qt::CaseSensitive); });
            else
                patterns << word;
        }
    }
    QStringList result;
    const QProcessEnvironment own = QProcessEnvironment::systemEnvironment();
    for (const QString& name : own.keys()) {
        if (std::ranges::any_of(patterns, [&](const QString& pattern) { return matches(name, pattern, Qt::CaseSensitive); }))
            result << name + u'=' + own.value(name);
    }
    for (const QString& variable : words("setenv")) {
        if (variable.indexOf(u'=') > 0)
            result << variable;
    }
    return result;
}

QString SshConfig::expandPath(const QString& path) const
{
    QString result = path;
    if (result == "~"_L1 || result.startsWith("~/"_L1) || result.startsWith("~\\"_L1))
        result.replace(0, 1, QDir::homePath());
    return QDir::fromNativeSeparators(expand(withVariables(result)));
}

} // namespace muxora
