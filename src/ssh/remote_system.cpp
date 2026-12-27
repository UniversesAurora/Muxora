#include "remote_system.hpp"

#include "ssh_connection.hpp"

#include <QHash>
#include <QRegularExpression>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

constexpr qsizetype mostOutput = 8 * 1024;

// Every login shell passes it on to sh as it is: there is no quote, backslash
// or "!" inside the quotes. First what sets a system apart that otherwise says
// that it is Debian or FreeBSD.
constexpr char command[] =
    "sh -c 'exec </dev/null 2>/dev/null;echo =begin;uname -s;"
    "for f in /usr/bin/pveversion /etc.defaults/VERSION /etc/config/uLinux.conf /etc/unraid-version "
    "/usr/local/sbin/opnsense-version /etc/rpi-issue /etc/openwrt_release /etc/vmware-release;"
    "do [ -f $f ]&&echo =$f;done;"
    "cat /etc/platform /etc/version;echo;"
    "cat /etc/os-release||cat /usr/lib/os-release||cat /etc/redhat-release'";

const QHash<QString, QString>& systemOfFile()
{
    static const QHash<QString, QString> systems{
        {u"/usr/bin/pveversion"_s, u"proxmox"_s},
        {u"/etc.defaults/VERSION"_s, u"synology"_s},
        {u"/etc/config/uLinux.conf"_s, u"qnap"_s},
        {u"/etc/unraid-version"_s, u"unraid"_s},
        {u"/usr/local/sbin/opnsense-version"_s, u"opnsense"_s},
        {u"/etc/rpi-issue"_s, u"raspberrypi"_s},
        {u"/etc/openwrt_release"_s, u"openwrt"_s},
        {u"/etc/vmware-release"_s, u"vmware"_s},
    };
    return systems;
}

// By a word of ID or ID_LIKE in os-release.
QString systemOfId(const QString& id)
{
    static const QHash<QString, QString> others{
        {u"archlinux"_s, u"arch"_s}, {u"manjaro-arm"_s, u"manjaro"_s}, {u"redhat"_s, u"rhel"_s},
        {u"amzn"_s, u"amazonlinux"_s}, {u"ol"_s, u"oraclelinux"_s}, {u"raspbian"_s, u"raspberrypi"_s},
        {u"photon"_s, u"vmware"_s}, {u"sles"_s, u"opensuse"_s}, {u"sled"_s, u"opensuse"_s}, {u"suse"_s, u"opensuse"_s},
    };
    static const QSet<QString> same{
        u"ubuntu"_s, u"debian"_s, u"fedora"_s, u"arch"_s, u"alpine"_s, u"centos"_s, u"rocky"_s, u"almalinux"_s,
        u"rhel"_s, u"kali"_s, u"manjaro"_s, u"nixos"_s, u"gentoo"_s, u"linuxmint"_s, u"pop"_s, u"elementary"_s,
        u"endeavouros"_s, u"cachyos"_s, u"void"_s, u"slackware"_s, u"openwrt"_s, u"deepin"_s, u"zorin"_s, u"devuan"_s,
        u"artix"_s, u"parrot"_s, u"garuda"_s, u"nobara"_s, u"freebsd"_s, u"openbsd"_s, u"netbsd"_s,
    };
    if (id.startsWith("opensuse"_L1))
        return u"opensuse"_s;
    return same.contains(id) ? id : others.value(id);
}

struct Sign {
    QRegularExpression pattern;
    QString system;
    bool certain = false;
};

Sign sign(const QString& pattern, const QString& system, bool certain = false)
{
    return {QRegularExpression(pattern, QRegularExpression::CaseInsensitiveOption | QRegularExpression::MultilineOption), system, certain};
}

const Sign* firstSign(const QList<Sign>& signs, const QString& text)
{
    const auto found = std::ranges::find_if(signs, [&](const Sign& sign) { return sign.pattern.match(text).hasMatch(); });
    return found == signs.end() ? nullptr : &*found;
}

class Search final : public SshUser {
public:
    Search(std::shared_ptr<SshConnection> connection, std::function<void(const QString&)> done, std::chrono::milliseconds timeout)
        : connection_(std::move(connection))
        , done_(std::move(done))
        , deadline_(timeout)
    {
    }
    ~Search() override { close(); }

    QDeadlineTimer nextTurn() const override { return deadline_; }

    bool takeTurn() override
    {
        SshConnection::System& system = connection_->system();
        if (step_ == Step::Wait) {
            if (system.known) {
                done_(system.name);
                return false;
            }
            if (system.asked) // The one that has comes first in every round.
                return true;
            system.asked = true;
            if (systemOfBanner(connection_->banner()).certain || !connection_->runsCommands())
                return finish();
            open();
        }
        if (connection_->lost() || !ssh_is_connected(connection_->session()) || deadline_.hasExpired())
            return finish();
        if (step_ == Step::Open) {
            const int result = ssh_channel_open_session(channel_);
            if (result == SSH_AGAIN)
                return true;
            if (result != SSH_OK) // It has no room for more. Commands may work all the same.
                return finish();
            connection_->addShell();
            opened_ = true;
            step_ = Step::Run;
        }
        if (step_ == Step::Run) {
            const int result = ssh_channel_request_exec(channel_, command);
            if (result == SSH_AGAIN)
                return true;
            if (result != SSH_OK) {
                if (ssh_is_connected(connection_->session()))
                    connection_->setRunsNoCommands();
                return finish();
            }
            step_ = Step::Read;
        }
        return ssh_channel_is_eof(channel_) || ssh_channel_is_closed(channel_) || output_.size() >= mostOutput ? finish() : true;
    }

private:
    enum class Step { Wait, Open, Run, Read };

    void open()
    {
        channel_ = ssh_channel_new(connection_->session());
        callbacks_.userdata = this;
        callbacks_.channel_data_function = [](ssh_session, ssh_channel, void* data, uint32_t size, int isError, void* self) {
            QByteArray& output = static_cast<Search*>(self)->output_;
            if (!isError)
                output.append(static_cast<const char*>(data), std::min(qsizetype(size), mostOutput - output.size()));
            return int(size);
        };
        ssh_callbacks_init(&callbacks_);
        ssh_set_channel_callbacks(channel_, &callbacks_);
        step_ = Step::Open;
    }
    void close()
    {
        if (!channel_)
            return;
        ssh_remove_channel_callbacks(channel_, &callbacks_);
        ssh_channel_free(std::exchange(channel_, nullptr)); // Closes it too.
        if (opened_)
            connection_->removeShell();
    }
    bool finish()
    {
        close();
        SshConnection::System& system = connection_->system();
        system.known = true;
        system.name = remoteSystem(connection_->banner(), output_);
        done_(system.name);
        return false;
    }

    std::shared_ptr<SshConnection> connection_;
    std::function<void(const QString&)> done_;
    QDeadlineTimer deadline_;
    Step step_ = Step::Wait;
    ssh_channel channel_ = nullptr;
    ssh_channel_callbacks_struct callbacks_{};
    bool opened_ = false;
    QByteArray output_;
};

} // namespace

QByteArrayView remoteSystemCommand()
{
    return command;
}

SystemOfBanner systemOfBanner(const QString& banner)
{
    static const QList<Sign> signs{
        sign(u"^SSH-[\\d.]+-ROSSSH"_s, u"mikrotik"_s, true),
        sign(u"^SSH-[\\d.]+-Cisco"_s, u"cisco"_s, true),
        sign(u"^SSH-[\\d.]+-(Huawei|H3C|Comware)"_s, u"huawei"_s, true),
        sign(u"^SSH-[\\d.]+-Forti"_s, u"fortinet"_s, true),
        sign(u"^SSH-[\\d.]+-(Juniper|NetScreen)"_s, u"juniper"_s, true),
        sign(u"for_Windows|WinSSHD|Bitvise"_s, u"windows"_s, true),
        sign(u"^SSH-[\\d.]+-Sun_SSH"_s, u"solaris"_s),
        sign(u"^SSH-[\\d.]+-dropbear"_s, u"linux"_s),
        sign(u" Raspbian"_s, u"raspberrypi"_s),
        sign(u" Ubuntu"_s, u"ubuntu"_s),
        sign(u" Debian"_s, u"debian"_s),
        sign(u" FreeBSD"_s, u"freebsd"_s),
        sign(u" NetBSD"_s, u"netbsd"_s),
    };
    const Sign* found = firstSign(signs, banner);
    return found ? SystemOfBanner{found->system, found->certain} : SystemOfBanner();
}

QString remoteSystem(const QString& banner, QByteArrayView output)
{
    const SystemOfBanner said = systemOfBanner(banner);
    if (said.certain)
        return said.system;

    // Before that comes what the shell says at the start.
    constexpr auto begin = "=begin\n"_L1;
    const QString all = QString::fromUtf8(output).remove(u'\r');
    const qsizetype start = all.indexOf(begin);
    if (start < 0)
        return said.system;
    const QString text = all.sliced(start + begin.size());

    static const QRegularExpression file(u"^=(/.+)$"_s, QRegularExpression::MultilineOption);
    if (const QString system = systemOfFile().value(file.match(text).captured(1)); !system.isEmpty())
        return system;
    static const QList<Sign> names{sign(u"TrueNAS"_s, u"truenas"_s), sign(u"pfSense"_s, u"pfsense"_s), sign(u"OPNsense"_s, u"opnsense"_s)};
    if (const Sign* found = firstSign(names, text))
        return found->system;

    static const QRegularExpression id(u"^ID=[\"']?([^\"'\\n]+)"_s, QRegularExpression::MultilineOption);
    static const QRegularExpression like(u"^ID_LIKE=[\"']?([^\"'\\n]+)"_s, QRegularExpression::MultilineOption);
    const QStringList ids = (id.match(text).captured(1) + u' ' + like.match(text).captured(1)).toLower().split(u' ', Qt::SkipEmptyParts);
    for (const QString& word : ids) {
        if (const QString system = systemOfId(word); !system.isEmpty())
            return system;
    }

    static const QList<Sign> releases{
        sign(u"^CentOS.* release"_s, u"centos"_s),
        sign(u"^Red Hat.* release"_s, u"rhel"_s),
        sign(u"\\ADarwin"_s, u"macos"_s),
        sign(u"\\AFreeBSD"_s, u"freebsd"_s),
        sign(u"\\AOpenBSD"_s, u"openbsd"_s),
        sign(u"\\ANetBSD"_s, u"netbsd"_s),
        sign(u"\\AVMkernel"_s, u"vmware"_s),
        sign(u"\\ASunOS"_s, u"solaris"_s),
        sign(u"\\A(MINGW|MSYS|CYGWIN)"_s, u"windows"_s),
    };
    if (const Sign* found = firstSign(releases, text))
        return found->system;
    return said.system.isEmpty() && text.startsWith("Linux"_L1) ? u"linux"_s : said.system;
}

void findRemoteSystem(const std::shared_ptr<SshConnection>& connection, std::function<void(const QString&)> done, std::chrono::milliseconds timeout)
{
    connection->add(std::make_shared<Search>(connection, std::move(done), timeout));
}

} // namespace muxora
