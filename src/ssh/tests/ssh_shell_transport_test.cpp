// SPDX-License-Identifier: MIT
#include "ssh/ssh_shell_transport.hpp"
#include "keys/key_vault.hpp"
#include "ssh_test_server.hpp"
#include "x11/x11_server.hpp"

#include <QDir>
#include <QLocalServer>
#include <QLocalSocket>
#include <QNetworkProxy>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>
#include <deque>

#include <libssh/libssh.h>
#include <windows.h>

using namespace Qt::StringLiterals;
using namespace muxora;

namespace {

// Someone at a terminal who answers questions from a list.
class Client {
public:
    using Answer = std::optional<QStringList>;

    explicit Client(const SshTarget& target, std::deque<Answer> answers = {}, const SshShellCommand& command = {})
        : answers_(std::move(answers))
        , transport_(std::make_unique<SshShellTransport>(
              target, command,
              [this](const SshQuestion& question, const SshReply& given) {
                  const auto reply = [this, given, secret = question.secret](const Answer& texts) {
                      if (!texts)
                          return given(std::nullopt);
                      given(SshAnswer(*texts, [this, secret](bool right) {
                          const std::lock_guard lock(mutex_);
                          judged_ << secret + (right ? u" right"_s : u" wrong"_s);
                      }));
                  };
                  Answer answer;
                  {
                      const std::lock_guard lock(mutex_);
                      questions_ << question;
                      if (answers_.empty()) {
                          pending_ = reply;
                          return; // Still thinking.
                      }
                      answer = answers_.front();
                      answers_.pop_front();
                  }
                  reply(answer);
              },
              terminal_core::Size{80, 24},
              TerminalTransport::Callbacks{[this](QByteArrayView bytes) {
                                               const std::lock_guard lock(mutex_);
                                               output_ += bytes;
                                           },
                                           [this](const TransportEnd& end) {
                                               const std::lock_guard lock(mutex_);
                                               ended_ = end;
                                           },
                                           [this](const QString& text) {
                                               const std::lock_guard lock(mutex_);
                                               output_ += text.toUtf8();
                                           },
                                           [this] {
                                               const std::lock_guard lock(mutex_);
                                               output_ += "<opened>";
                                           }}))
    {
    }

    [[nodiscard]] QByteArray output() const
    {
        const std::lock_guard lock(mutex_);
        return output_;
    }
    [[nodiscard]] std::optional<TransportEnd> ended() const
    {
        const std::lock_guard lock(mutex_);
        return ended_;
    }
    [[nodiscard]] QList<SshQuestion> questions() const
    {
        const std::lock_guard lock(mutex_);
        return questions_;
    }
    [[nodiscard]] QStringList judged() const
    {
        const std::lock_guard lock(mutex_);
        return judged_;
    }
    // To the question that found no answer ready.
    void reply(const Answer& answer)
    {
        std::function<void(Answer)> pending;
        {
            const std::lock_guard lock(mutex_);
            pending.swap(pending_);
        }
        pending(answer);
    }
    SshShellTransport& transport() { return *transport_; }
    void leave() { transport_.reset(); }

private:
    mutable std::mutex mutex_;
    std::deque<Answer> answers_;
    QList<SshQuestion> questions_;
    QStringList judged_;
    std::function<void(Answer)> pending_;
    QByteArray output_;
    std::optional<TransportEnd> ended_;
    std::unique_ptr<SshShellTransport> transport_;
};

const Client::Answer yes = QStringList();

} // namespace

class SshShellTransportTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { userServers_ = userServers(); }
    void cleanupTestCase() { QCOMPARE(userServers(), userServers_); }
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        configure({});
    }
    void cleanup()
    {
        server_.reset();
        directory_.reset();
    }

    void logsInWithAPassword()
    {
        serve({"secret"});
        Client client(target(), {yes, QStringList{u"wrong"_s}, QStringList{u"secret"_s}});
        QTRY_VERIFY(client.output().contains("size 80x24"));
        // The screen is cleared for the server before it writes.
        const QByteArray output = client.output();
        QVERIFY(output.indexOf("<opened>") >= 0 && output.lastIndexOf("<opened>") < output.indexOf("welcome"));
        const auto questions = client.questions();
        QCOMPARE(questions.size(), 3);
        QVERIFY(questions.at(0).text.contains(u"SHA256:"_s));
        QVERIFY(questions.at(0).prompts.isEmpty());
        QVERIFY(questions.at(1).prompts.first().hidden);
        QVERIFY(questions.at(1).text.isEmpty());
        QVERIFY(!questions.at(2).text.isEmpty()); // That the first was wrong.

        client.transport().write("hello\r");
        QTRY_VERIFY(client.output().contains("[hello]"));
        client.transport().resize({132, 43});
        QTRY_VERIFY(client.output().contains("size 132x43"));
        client.transport().write("exit 7\r");
        QTRY_VERIFY(client.ended());
        QCOMPARE(client.ended()->exitCode, 7);
        QVERIFY(client.ended()->error.isEmpty());
    }

    void saysThatAServerHungUp()
    {
        serve({.nobody = true});
        Client client(target());
        QTRY_VERIFY(client.ended());
        QCOMPARE(client.ended()->error, u"The connection to me@127.0.0.1 was lost."_s);
    }

    // Nobody has to wait for the login to go on typing.
    void sendsWhatWasTypedDuringTheLogin()
    {
        serve({"secret"});
        Client client(target(), {yes});
        QTRY_COMPARE(client.questions().size(), 2);
        client.transport().write("early\r");
        client.reply(QStringList{u"secret"_s});
        QTRY_VERIFY(client.output().contains("[early]"));
    }

    // By a command that becomes the shell; or else by the shell itself, with
    // what was typed early.
    void startsTheShellByACommand_data()
    {
        QTest::addColumn<SshTestServer::Commands>("commands");
        QTest::addColumn<bool>("marked");
        QTest::addColumn<int>("logins");
        QTest::addColumn<int>("opened"); // Only for what can take input.
        QTest::newRow("works") << SshTestServer::Commands::Run << true << 1 << 1;
        QTest::newRow("refused") << SshTestServer::Commands::Refuse << false << 1 << 1;
        QTest::newRow("fails") << SshTestServer::Commands::Fail << false << 1 << 2;
        QTest::newRow("hangs up") << SshTestServer::Commands::HangUp << false << 2 << 1;
    }
    void startsTheShellByACommand()
    {
        QFETCH(SshTestServer::Commands, commands);
        QFETCH(bool, marked);
        QFETCH(int, logins);
        QFETCH(int, opened);
        SshTestServer::Accepts accepts;
        accepts.publicKey = makeKey(u"id_ed25519"_s);
        accepts.commands = commands;
        serve(accepts);
        Client client(target(), {}, {"noise <mark>", "<mark>"});
        QTRY_COMPARE(client.questions().size(), 1);
        client.transport().write("early\r");
        client.reply(QStringList());
        QTRY_VERIFY(client.output().contains("[early]"));
        QCOMPARE(client.output().contains("<mark>"), marked);
        QCOMPARE(client.output().contains("welcome"), !marked);
        QCOMPARE(server_->logins(), logins);
        QCOMPARE(client.output().count("<opened>"), opened);
        client.transport().write("exit 3\r");
        QTRY_VERIFY(client.ended());
        QCOMPARE(client.ended()->exitCode, 3);
    }

    // If a wrapper command prints its mark and then fails to exec the login shell
    // before any user input, the transport falls back to a plain login shell.
    void fallsBackToPlainShellWhenCommandExitsNonZeroAfterMark()
    {
        if (SshTestServer::shellProgram().isEmpty())
            QSKIP("No sh found through Git or PATH");

        SshTestServer::Accepts accepts;
        accepts.publicKey = makeKey(u"id_ed25519"_s);
        accepts.shellDirectory = directory_->path();
        serve(accepts);

        Client client(target(), {yes}, {"printf '<mark>\\n'; exit 127", "<mark>"});
        QTRY_VERIFY2(client.output().contains("welcome"), client.output());
        QVERIFY(!client.ended().has_value());
        client.transport().write("hello\r");
        QTRY_VERIFY(client.output().contains("[hello]"));
        client.transport().write("exit 5\r");
        QTRY_VERIFY(client.ended());
        QCOMPARE(client.ended()->exitCode, 5);
    }

    // What was typed meanwhile must not be taken for it.
    void tellsACommandWhatItAsksForFirst()
    {
        SshTestServer::Accepts accepts;
        accepts.password = "secret";
        accepts.commands = SshTestServer::Commands::Run;
        serve(accepts);
        Client client(target(), {yes, QStringList{u"secret"_s}}, {"<mark>", "<mark>", true});
        client.transport().write("typed\r");
        QTRY_VERIFY(client.output().contains("<mark>"));
        client.transport().teller()("told\r");
        QTRY_VERIFY(client.output().contains("[typed]"));
        QVERIFY2(client.output().indexOf("[told]") < client.output().indexOf("[typed]") && client.output().contains("[told]"),
                 client.output());
    }

    // Its file has no secret, so there is no passphrase to ask for.
    void tellsThatASecurityKeyNeedsAnAgent()
    {
        QByteArray blob;
        for (const QByteArray& part : {QByteArray("sk-ssh-ed25519@openssh.com"), QByteArray(32, 'k'), QByteArray("ssh:")})
            blob += QByteArray(3, '\0') + char(part.size()) + part;
        QFile file(directory_->filePath(u"id_sk.pub"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("sk-ssh-ed25519@openssh.com " + blob.toBase64() + " key\n");
        file.close();
        SshTestServer::Accepts accepts;
        accepts.password = "secret";
        accepts.publicKey = blob.toBase64();
        serve(accepts);
        configure("IdentityFile \"" + directory_->filePath(u"id_sk"_s).toUtf8() + "\"\n");
        Client client(target(), {yes, QStringList{u"secret"_s}});
        QTRY_VERIFY2(client.output().contains("welcome"), client.output());
        QCOMPARE(client.questions().size(), 2); // About the server, and the password.
        QVERIFY2(client.output().contains("id_sk"), client.output());

        // Nor may that be lost when there is no other way to log in.
        accepts.password.clear();
        serve(accepts);
        Client refused(target(), {yes});
        QTRY_VERIFY(refused.ended());
        QVERIFY2(refused.output().contains("id_sk"), refused.output());
    }

    // In place of ours, and also when it fails.
    void runsTheCommandOfTheConfiguration()
    {
        SshTestServer::Accepts accepts;
        accepts.publicKey = makeKey(u"id_ed25519"_s);
        accepts.commands = SshTestServer::Commands::Run;
        serve(accepts);
        configure("RemoteCommand watch \"%n\"\nSetEnv TERM=xterm REFUSED=1 LANG=C\n");
        Client client(target(), {yes}, {"ours", "<mark>"});
        client.transport().write("env\r");
        QTRY_VERIFY2(client.output().contains("env TERM=xterm COLORTERM=truecolor LANG=C\r"), client.output());
        QVERIFY2(client.output().contains("watch \"" + target().host.toUtf8() + '"') && !client.output().contains("ours"),
                 client.output());
        client.transport().write("exit 3\r");
        QTRY_VERIFY(client.ended());
        QCOMPARE(client.ended()->exitCode, 3);
        QVERIFY(!client.output().contains("welcome"));
    }

    void saysWhichTerminalItIs()
    {
        SshTestServer::Accepts accepts;
        accepts.publicKey = makeKey(u"id_ed25519"_s);
        accepts.commands = SshTestServer::Commands::Run;
        serve(accepts);
        configure("RemoteCommand watch\nSetEnv TERM=xterm LANG=C\n");
        Client client(target(), {yes}, {.terminal = "vt100"});
        client.transport().write("env\r");
        QTRY_VERIFY2(client.output().contains("env TERM=vt100 LANG=C\r"), client.output());
    }

    // Some accounts may run one program only, whatever is asked for.
    void staysWithAProgramTheServerRunsInstead()
    {
        SshTestServer::Accepts accepts;
        accepts.password = "secret";
        accepts.commands = SshTestServer::Commands::Run;
        serve(accepts);
        Client client(target(), {yes, QStringList{u"secret"_s}}, {"a menu", "<mark>"});
        QTRY_VERIFY(client.output().contains("a menu"));
        client.transport().write("one\r");
        QTRY_VERIFY(client.output().contains("[one]"));
        client.transport().write("exit 3\r");
        QTRY_VERIFY(client.ended());
        QCOMPARE(client.ended()->exitCode, 3);
        QVERIFY(!client.output().contains("welcome"));
    }

    void trustsAKeyFromTheCommand()
    {
        serve({"secret"});
        configure("StrictHostKeyChecking yes\n"
                  "KnownHostsCommand cmd.exe /d /c if %I==HOSTNAME echo %H %t %K %f\n");
        Client client(target(), {QStringList{u"secret"_s}});
        QTRY_VERIFY(client.output().contains("size"));
        QVERIFY(!QFile::exists(directory_->filePath(u"known_hosts"_s)));
    }

    void refusesARevokedKeyEvenWhenKnown_data()
    {
        QTest::addColumn<bool>("command");
        QTest::newRow("in the file") << false;
        QTest::newRow("by the command") << true;
    }
    void refusesARevokedKeyEvenWhenKnown()
    {
        QFETCH(bool, command);
        serve({"secret"});
        Client first(target(), {yes, QStringList{u"secret"_s}});
        QTRY_VERIFY(first.output().contains("size"));
        first.leave();
        if (command) {
            configure("KnownHostsCommand cmd.exe /d /c echo @revoked %H %t %K\n");
        } else {
            QFile known(directory_->filePath(u"known_hosts"_s));
            QVERIFY(known.open(QIODevice::ReadWrite));
            const QByteArray line = known.readAll();
            known.write("@revoked " + line);
        }
        Client next(target());
        QTRY_VERIFY(next.ended());
        QVERIFY2(next.ended()->error.contains(u"revoked"_s), qPrintable(next.ended()->error));
        QVERIFY(next.questions().isEmpty());
    }

    void obeysTheListOfRevokedKeys_data()
    {
        QTest::addColumn<QByteArray>("list"); // Null: there is none.
        QTest::addColumn<bool>("connects");
        QTest::newRow("this key") << "# Lost\n" + QByteArray("KEY some comment\n") << false;
        QTest::newRow("another") << QByteArray("ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIAABAgMEBQYHCAkKCwwNDg8QERITFBUWFxgZGhscHR4f\n") << true;
        QTest::newRow("binary") << QByteArray("SSHKRL\n\0rest", 12) << false;
        QTest::newRow("missing") << QByteArray() << false;
    }
    void obeysTheListOfRevokedKeys()
    {
        QFETCH(QByteArray, list);
        QFETCH(bool, connects);
        serve({"secret"});
        Client first(target(), {yes, QStringList{u"secret"_s}});
        QTRY_VERIFY(first.output().contains("size"));
        first.leave();
        QFile known(directory_->filePath(u"known_hosts"_s));
        QVERIFY(known.open(QIODevice::ReadOnly));
        const QByteArray line = known.readLine().trimmed();
        if (!list.isNull()) {
            QFile file(directory_->filePath(u"revoked"_s));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(list.replace("KEY", line.mid(line.indexOf(' ') + 1)));
        }
        // Also when no other key of it would be looked at.
        configure("NoHostAuthenticationForLocalhost yes\nRevokedHostKeys \"" + directory_->filePath(u"revoked"_s).toUtf8() + "\"\n");
        Client next(target(), {QStringList{u"secret"_s}});
        QTRY_VERIFY(next.ended() || next.output().contains("size"));
        QCOMPARE(!next.ended(), connects);
        QCOMPARE(server_->logins(), connects ? 2 : 1);
    }

    // But one with a name of its own is looked up by that.
    void trustsThisComputerWhenTold()
    {
        serve({"secret"});
        configure("NoHostAuthenticationForLocalhost yes\n");
        Client client(target(), {QStringList{u"secret"_s}});
        QTRY_VERIFY(client.output().contains("size"));
        QVERIFY(!QFile::exists(directory_->filePath(u"known_hosts"_s)));
        configure("NoHostAuthenticationForLocalhost yes\nHostKeyAlias other\n");
        Client named(target(), {yes, QStringList{u"secret"_s}});
        QTRY_VERIFY(named.output().contains("size"));
        QCOMPARE(named.questions().size(), 2);
    }

    void refusesWhenTheCommandFails()
    {
        serve({"secret"});
        configure("StrictHostKeyChecking no\nKnownHostsCommand cmd.exe /d /c exit 1\n");
        Client client(target(), {QStringList{u"secret"_s}});
        QTRY_VERIFY(client.ended());
        QVERIFY(client.ended()->error.contains(u"KnownHostsCommand"_s));
        QCOMPARE(server_->logins(), 0);
    }

    void remembersTheHostKey()
    {
        serve({"secret"});
        Client first(target(), {yes, QStringList{u"secret"_s}});
        QTRY_VERIFY(first.output().contains("size"));
        Client second(target(u"other"_s), {QStringList{u"secret"_s}});
        QTRY_VERIFY(second.output().contains("size"));
        QCOMPARE(second.questions().size(), 1);
    }

    void usesOneConnectionForSeveralShells()
    {
        serve({"secret"});
        Client first(target(), {yes});
        QTRY_COMPARE(first.questions().size(), 2);
        Client meanwhile(target()); // Waits for that login instead of asking too.
        QTRY_VERIFY(meanwhile.output().contains("127.0.0.1"));
        first.reply(QStringList{u"secret"_s});
        Client later(target());
        for (Client* client : {&first, &meanwhile, &later})
            QTRY_VERIFY(client->output().contains("size"));
        QCOMPARE(server_->logins(), 1);
        QVERIFY(meanwhile.questions().isEmpty() && later.questions().isEmpty());
        first.transport().write("exit 0\r");
        QTRY_VERIFY(first.ended());
        later.leave();
        meanwhile.transport().write("hello\r");
        QTRY_VERIFY(meanwhile.output().contains("[hello]"));
        meanwhile.leave();
        QTRY_COMPARE(server_->connections(), 0);
    }

    // Who cancels one login may still want the other.
    void asksAgainAfterAnotherLoginWasCancelled()
    {
        serve({"secret"});
        Client first(target(), {yes});
        QTRY_COMPARE(first.questions().size(), 2);
        Client second(target(), {QStringList{u"secret"_s}});
        QTRY_VERIFY(second.output().contains("127.0.0.1"));
        first.reply(std::nullopt);
        QTRY_VERIFY(second.output().contains("size"));
        QTRY_VERIFY(first.ended());
    }

    void opensAnotherConnectionWhenOneIsFull()
    {
        SshTestServer::Accepts accepts;
        accepts.publicKey = makeKey(u"id_ed25519"_s);
        accepts.shells = 2;
        serve(accepts);
        std::vector<std::unique_ptr<Client>> clients;
        for (int i = 0; i < 5; ++i) {
            clients.push_back(std::make_unique<Client>(target(), std::deque<Client::Answer>{yes}));
            QTRY_VERIFY(clients.back()->output().contains("size"));
        }
        QCOMPARE(server_->connections(), 3);
        // There is room again.
        clients.erase(clients.begin());
        clients.push_back(std::make_unique<Client>(target()));
        QTRY_VERIFY(clients.back()->output().contains("size"));
        QCOMPARE(server_->connections(), 3);
    }

    void refusesAChangedHostKey_data()
    {
        QTest::addColumn<QByteArray>("option");
        QTest::newRow("usually") << QByteArray();
        QTest::newRow("told not to check") << QByteArray("StrictHostKeyChecking no\n");
    }
    void refusesAChangedHostKey()
    {
        QFETCH(QByteArray, option);
        configure(option);
        serve({"secret"});
        QFile known(directory_->filePath(u"known_hosts"_s));
        QVERIFY(known.open(QIODevice::WriteOnly));
        known.write("[127.0.0.1]:" + QByteArray::number(server_->port()) + " ssh-ed25519 " + makeKey(u"other"_s) + "\n");
        known.close();
        Client client(target(), {yes, QStringList{u"secret"_s}});
        QTRY_VERIFY(client.ended());
        QVERIFY(client.questions().isEmpty());
        QVERIFY(client.ended()->error.contains(u"known_hosts"_s));
        QCOMPARE(server_->logins(), 0);
    }

    void obeysHowStrictToBe_data()
    {
        QTest::addColumn<QByteArray>("value");
        QTest::addColumn<bool>("connects");
        QTest::newRow("only known ones") << QByteArray("yes") << false;
        QTest::newRow("new ones too") << QByteArray("accept-new") << true;
        QTest::newRow("not at all") << QByteArray("no") << true;
    }
    void obeysHowStrictToBe()
    {
        QFETCH(QByteArray, value);
        QFETCH(bool, connects);
        serve({"secret"});
        configure("StrictHostKeyChecking " + value + "\n");
        Client client(target(), {QStringList{u"secret"_s}});
        QTRY_VERIFY(client.ended() || client.output().contains("size"));
        QCOMPARE(!client.ended(), connects);
        QCOMPARE(client.questions().size(), connects ? 1 : 0); // The password.
        QCOMPARE(QFile::exists(directory_->filePath(u"known_hosts"_s)), connects);
    }

    // One server under two addresses, as behind a name that moves.
    void knowsAServerByItsAlias()
    {
        serve({"secret"});
        const QString files = directory_->path() + u"/first "_s + directory_->path() + u"/second"_s;
        configure("HostKeyAlias cluster\nUserKnownHostsFile " + files.toUtf8() + "\n");
        {
            Client client(target(), {yes, QStringList{u"secret"_s}});
            QTRY_VERIFY(client.output().contains("size"));
        }
        QFile known(directory_->filePath(u"first"_s));
        QVERIFY(known.open(QIODevice::ReadOnly));
        QVERIFY(known.readAll().startsWith("cluster "));
        known.close();
        QVERIFY(known.rename(directory_->filePath(u"second"_s)));
        SshTarget other = target();
        other.host = u"localhost"_s;
        Client client(other, {QStringList{u"secret"_s}});
        QTRY_VERIFY(client.output().contains("size"));
    }

    void sendsNothingToADistrustedServer()
    {
        serve({"secret"});
        Client client(target(), {std::nullopt});
        QTRY_VERIFY(client.ended());
        QVERIFY(!client.ended()->error.isEmpty());
        QVERIFY(!QFile::exists(directory_->filePath(u"known_hosts"_s)));
    }

    void logsInWithAKey()
    {
        SshTestServer::Accepts accepts;
        accepts.publicKey = makeKey(u"id_ed25519"_s);
        serve(accepts);
        Client client(target(), {yes});
        QTRY_VERIFY(client.output().contains("size"));
        QCOMPARE(client.questions().size(), 1);
    }

    void asksForThePassphraseOfAKey()
    {
        SshTestServer::Accepts accepts;
        accepts.publicKey = makeKey(u"id_ed25519"_s, "opensesame");
        serve(accepts);
        Client client(target(), {yes, QStringList{u"wrong"_s}, QStringList{u"opensesame"_s}});
        QTRY_VERIFY(client.output().contains("size"));
        QCOMPARE(client.questions().size(), 3);
        QVERIFY(client.questions().at(1).text.contains(u"id_ed25519"_s));
    }

    void usesAKeyThatMuxoraKeeps()
    {
        KeyVault vault(directory_->path());
        const SshKey key = SshKey::generate(SshKey::Algorithm::Ed25519, u"me@laptop"_s, "opensesame");
        QString error;
        const QUuid id = vault.add(u"work"_s, key, &error);
        QVERIFY2(!id.isNull(), qPrintable(error));
        SshTestServer::Accepts accepts;
        accepts.publicKey = key.publicKey.text.section(u' ', 1).toLatin1();
        serve(accepts);
        configure("IdentityFile " + KeyVault::reference(QUuid::createUuid()).toUtf8() + "\nIdentityFile "
                  + KeyVault::reference(id).toUtf8() + "\n");
        SshTarget target = this->target();
        target.userDirectory = directory_->path();
        Client client(target, {yes, QStringList{u"opensesame"_s}});
        QTRY_VERIFY2(client.output().contains("size"), client.output());
        QCOMPARE(client.questions().at(1).text, u"work"_s);
        QVERIFY(client.output().contains("cannot be used")); // The one that is not there.
    }

    void answersQuestionsOfTheServer()
    {
        SshTestServer::Accepts accepts;
        accepts.answers = {u"Rex"_s, u"123456"_s};
        serve(accepts);
        Client client(target(), {yes, QStringList{u"Rex"_s, u"0"_s}, QStringList{u"Rex"_s, u"123456"_s}});
        QTRY_VERIFY(client.output().contains("size"));
        const SshQuestion question = client.questions().at(1);
        QCOMPARE(question.prompts.size(), 2);
        QVERIFY(!question.prompts.at(0).hidden);
        QVERIFY(question.prompts.at(1).hidden);
        QVERIFY(question.text.contains(u"Answer them."_s));
    }

    // So that it can be used again. Another factor is new each time.
    void tellsWhetherAPasswordWasRight_data()
    {
        QTest::addColumn<QByteArray>("password");
        QTest::addColumn<QStringList>("answers");
        QTest::addColumn<QString>("secret");
        QTest::newRow("password") << QByteArray("secret") << QStringList() << u"password/me@127.0.0.1:%1"_s;
        QTest::newRow("as a question") << QByteArray() << QStringList(u"secret"_s) << u"password/me@127.0.0.1:%1"_s;
        QTest::newRow("other questions") << QByteArray() << QStringList({u"secret"_s, u"secret"_s}) << QString();
    }
    void tellsWhetherAPasswordWasRight()
    {
        QFETCH(QByteArray, password);
        QFETCH(QStringList, answers);
        QFETCH(QString, secret);
        SshTestServer::Accepts accepts{password};
        accepts.answers = answers;
        serve(accepts);
        Client client(target(), {yes, QStringList{u"wrong"_s, u"wrong"_s}, QStringList{u"secret"_s, u"secret"_s}});
        QTRY_VERIFY2(client.output().contains("size"), client.output());
        if (!secret.isEmpty())
            secret = secret.arg(server_->port());
        QCOMPARE(client.questions().at(1).secret, secret);
        QCOMPARE(client.judged(), secret.isEmpty() ? QStringList() : QStringList({secret + u" wrong"_s, secret + u" right"_s}));
    }

    void connectsAgainWhenTheUserTookTooLong()
    {
        serve({"secret"});
        Client client(target());
        QTRY_COMPARE(client.questions().size(), 1); // Whether to trust it.
        server_->giveUpOnLogins();
        QTRY_COMPARE(server_->connections(), 0);
        client.reply(yes);
        QTRY_COMPARE(client.questions().size(), 2);
        server_->giveUpOnLogins();
        QTRY_COMPARE(server_->connections(), 0);
        client.reply(QStringList(u"secret"_s));
        QTRY_COMPARE(client.questions().size(), 3); // Nobody here remembers it.
        client.reply(QStringList(u"secret"_s));
        QTRY_VERIFY2(client.output().contains("size"), client.output());
    }

    void givesUpWhenTheUserDoes()
    {
        serve({"secret"});
        Client client(target(), {yes, std::nullopt});
        QTRY_VERIFY(client.ended());
        QVERIFY(!client.ended()->error.isEmpty());
        QCOMPARE(client.questions().size(), 2);
    }

    void takesTheConfiguration()
    {
        serve({"secret"});
        configure("Host work\n  HostName 127.0.0.1\n  User somebody\n  Port " + QByteArray::number(server_->port()) + "\n");
        SshTarget work;
        work.host = u"work"_s;
        work.directory = directory_->path();
        Client client(work, {yes, QStringList{u"secret"_s}});
        QTRY_VERIFY(client.output().contains("size"));
        QVERIFY(client.questions().at(1).title.contains(u"somebody@work"_s));
    }

    void usesTheKeysItIsTold()
    {
        makeKey(u"id_ed25519"_s, "never asked for");
        SshTestServer::Accepts accepts;
        QVERIFY(QDir(directory_->path()).mkdir(u"100%h"_s));
        accepts.publicKey = makeKey(u"100%h/work"_s);
        serve(accepts);
        configure("IdentityFile \"" + directory_->path().toUtf8() + "/100%%h/work\"\n");
        Client client(target(), {yes});
        QTRY_VERIFY(client.output().contains("size"));
        QCOMPARE(client.questions().size(), 1);
    }

    void usesAKeyOfPuTTY()
    {
        const QString file = QFINDTESTDATA("data/ppk/PuTTY3.Ed25519.Encrypted.Argon2i.12345.ppk");
        SshTestServer::Accepts accepts;
        QFile key(file);
        QVERIFY(key.open(QIODevice::ReadOnly));
        const QByteArrayList lines = key.readAll().split('\n');
        accepts.publicKey = lines.at(4).trimmed() + lines.at(5).trimmed(); // Below "Public-Lines: 2".
        serve(accepts);
        configure("IdentityFile \"" + file.toUtf8() + "\"\n");
        Client client(target(), {yes, QStringList{u"wrong"_s}, QStringList{u"12345"_s}});
        QTRY_VERIFY(client.output().contains("size"));
        QCOMPARE(client.questions().size(), 3);
    }

    void obeysTheOrderOfMethods()
    {
        SshTestServer::Accepts accepts{"secret"};
        accepts.answers = {u"Rex"_s, u"123456"_s};
        serve(accepts);
        configure("PreferredAuthentications password,keyboard-interactive\nNumberOfPasswordPrompts 1\n");
        Client client(target(), {yes, QStringList{u"wrong"_s}});
        QTRY_VERIFY(client.ended());
        QCOMPARE(client.questions().size(), 2);
        QVERIFY(client.questions().at(1).title.contains(u"me@127.0.0.1"_s));
        QCOMPARE(client.questions().at(1).prompts.size(), 1); // Not the two of the other method.
    }

    void obeysForbiddenMethods()
    {
        serve({"secret"});
        configure("PasswordAuthentication no\n");
        Client client(target(), {yes, QStringList{u"secret"_s}});
        QTRY_VERIFY(client.ended());
        QCOMPARE(client.questions().size(), 1); // Only about the host key.
        QCOMPARE(server_->logins(), 0);
    }

    void goesThroughOtherServers_data()
    {
        QTest::addColumn<QByteArray>("option");
        QTest::addColumn<int>("servers");
        QTest::newRow("one") << QByteArray("ProxyJump near") << 1;
        QTest::newRow("two") << QByteArray("ProxyJump near,middle") << 2;
        QTest::newRow("as a command") << QByteArray("ProxyCommand ssh -W %h:%p near") << 1;
    }
    void goesThroughOtherServers()
    {
        QFETCH(QByteArray, option);
        QFETCH(int, servers);
        SshTestServer::Accepts accepts;
        accepts.publicKey = makeKey(u"id_ed25519"_s);
        serve(accepts);
        SshTestServer first(directory_->filePath(u"near_key"_s), accepts);
        SshTestServer second(directory_->filePath(u"middle_key"_s), accepts);
        const auto host = [](const char* name, int port) {
            return QByteArray("Host ") + name + "\n  HostName 127.0.0.1\n  Port " + QByteArray::number(port) + "\n";
        };
        configure(host("near", first.port()) + host("middle", second.port()) + host("far", server_->port()) + "  "
                  + option + "\n");
        SshTarget behind;
        behind.host = u"far"_s;
        behind.directory = directory_->path();
        {
            Client client(behind, {yes, yes, yes});
            QTRY_VERIFY(client.output().contains("size"));
            behind.user = u"other"_s;
            Client another(behind); // Through the same ones.
            QTRY_VERIFY(another.output().contains("size"));
            QCOMPARE(first.logins() + second.logins(), servers);
            QCOMPARE(server_->logins(), 2);
            another.leave();
            QCOMPARE(first.forwards() + second.forwards(), servers + 1);
            client.transport().write("flood 3000000\r");
            QTRY_VERIFY(client.output().contains("done"));
            client.transport().write("exit 0\r");
            QTRY_VERIFY(client.ended());
            QCOMPARE(client.ended()->exitCode, 0);
        }
    }

    // Which stays connected to the one it goes through.
    void tellsWhenAServerBehindAnotherIsLost()
    {
        serve({"secret"});
        SshTestServer between(directory_->filePath(u"near_key"_s), {"secret"});
        configure("Host far\n  HostName 127.0.0.1\n  Port " + QByteArray::number(server_->port())
                  + "\n  ProxyJump 127.0.0.1:" + QByteArray::number(between.port()) + "\n");
        SshTarget behind;
        behind.host = u"far"_s;
        behind.directory = directory_->path();
        const QStringList password{u"secret"_s};
        Client client(behind, {yes, password, yes, password});
        QTRY_VERIFY(client.output().contains("size"));
        client.transport().write("drop\r");
        QTRY_VERIFY(client.ended());
        QVERIFY(client.ended()->error.contains(u"far"_s));
    }

    void passesPortsOn_data()
    {
        QTest::addColumn<QByteArray>("option");
        QTest::addColumn<bool>("asProxy");
        QTest::newRow("from here") << QByteArray("LocalForward PORT 127.0.0.1:TARGET") << false;
        QTest::newRow("from here, to anywhere") << QByteArray("DynamicForward PORT") << true;
        QTest::newRow("from the server") << QByteArray("RemoteForward PORT localhost:TARGET") << false;
        QTest::newRow("from the server, to anywhere") << QByteArray("RemoteForward PORT") << true;
    }
    void passesPortsOn()
    {
        QFETCH(QByteArray, option);
        QFETCH(bool, asProxy);
        QTcpServer echo;
        QVERIFY(echo.listen(QHostAddress::LocalHost));
        connect(&echo, &QTcpServer::newConnection, &echo, [&] {
            QTcpSocket* socket = echo.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket] { socket->write(socket->readAll()); });
        });
        const quint16 port = freePort();
        serve({"secret"});
        configure(option.replace("PORT", QByteArray::number(port)).replace("TARGET", QByteArray::number(echo.serverPort())) + '\n');
        Client client(target(), {yes, QStringList{u"secret"_s}});
        QTRY_VERIFY(client.output().contains("size"));

        QByteArray received[2];
        QTcpSocket sockets[2]; // At the same time.
        const QByteArray much(2'500'000, 'x'); // More than may be under way.
        for (int i = 0; i < 2; ++i) {
            QTcpSocket& socket = sockets[i];
            connect(&socket, &QTcpSocket::readyRead, &socket, [&socket, &all = received[i]] { all += socket.readAll(); });
            socket.setProxy(asProxy ? QNetworkProxy(QNetworkProxy::Socks5Proxy, u"127.0.0.1"_s, port) : QNetworkProxy::NoProxy);
            socket.connectToHost(asProxy ? u"localhost"_s : u"127.0.0.1"_s, asProxy ? echo.serverPort() : port);
            QTRY_COMPARE(socket.state(), QAbstractSocket::ConnectedState);
            socket.write(much + char('0' + i));
        }
        for (int i = 0; i < 2; ++i)
            QTRY_COMPARE_WITH_TIMEOUT(received[i].size(), much.size() + 1, 20'000);
        QVERIFY(received[0].endsWith('0') && received[1].endsWith('1'));
        // One that ends is not noticed by the other.
        sockets[0].disconnectFromHost();
        sockets[1].write("more");
        QTRY_VERIFY(received[1].endsWith("more"));

        client.leave(); // Nobody else needs the port.
        QTRY_COMPARE(sockets[1].state(), QAbstractSocket::UnconnectedState);
        QTRY_VERIFY(QTcpServer().listen(QHostAddress::LocalHost, port));
    }

    // Also when the server wants another connection for the second one.
    void passesPortsOnOnceForAllTerminals()
    {
        SshTestServer::Accepts accepts;
        accepts.publicKey = makeKey(u"id_ed25519"_s);
        accepts.shells = 1;
        serve(accepts);
        const quint16 port = freePort();
        configure("LocalForward " + QByteArray::number(port) + " 127.0.0.1:1\nExitOnForwardFailure yes\n");
        Client first(target(), {yes});
        QTRY_VERIFY(first.output().contains("size"));
        Client second(target());
        QTRY_VERIFY(second.output().contains("size"));
        QCOMPARE(server_->logins(), 2);
        first.transport().write("exit 0\r"); // It had the port, which stays for the second.
        QTRY_VERIFY(first.ended());
        QVERIFY(!QTcpServer().listen(QHostAddress::LocalHost, port));
        second.leave();
        QTRY_VERIFY(QTcpServer().listen(QHostAddress::LocalHost, port));
    }

    void tellsWhenAPortIsTaken_data()
    {
        QTest::addColumn<QByteArray>("option");
        QTest::newRow("here") << QByteArray("LocalForward");
        QTest::newRow("on the server") << QByteArray("RemoteForward");
    }
    void tellsWhenAPortIsTaken()
    {
        QFETCH(QByteArray, option);
        QTcpServer other;
        QVERIFY(other.listen(QHostAddress::LocalHost));
        const QByteArray forward = option + ' ' + QByteArray::number(other.serverPort()) + " 127.0.0.1:1\n";
        SshTestServer::Accepts accepts;
        accepts.publicKey = makeKey(u"id_ed25519"_s);
        serve(accepts);
        configure(forward);
        Client client(target(), {yes});
        QTRY_VERIFY(client.output().contains("size"));
        const QByteArray output = client.output();
        QVERIFY2(output.indexOf(QByteArray::number(other.serverPort()) + " → ") > output.indexOf("<opened>"), output); // Where it stays.
        client.leave();

        configure(forward + "ExitOnForwardFailure yes\n");
        Client strict(target());
        QTRY_VERIFY(strict.ended());
        QVERIFY2(strict.ended()->error.contains(QString::number(other.serverPort())), qPrintable(strict.ended()->error));
    }

    // Whatever the server wrote meanwhile, it all comes once it is wanted.
    void holdsTheOutput()
    {
        serve({"secret"});
        configure({});
        Client client(target(), {yes, {{u"secret"_s}}});
        QTRY_VERIFY(client.output().contains("size"));
        client.transport().hold(true);
        const QByteArray before = client.output();
        client.transport().write("flood 1000000\rexit 3\r");
        QTest::qWait(300);
        QCOMPARE(client.output(), before);
        QVERIFY(!client.ended());
        client.transport().hold(false);
        QTRY_VERIFY(client.ended());
        QCOMPARE(client.ended()->exitCode, 3);
        QVERIFY(client.output().size() > before.size() + 1'000'000);
        QVERIFY(client.output().contains("done"));
    }

    void lendsTheAgent_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("told"); // That a server asks.
        QTest::newRow("another") << u"muxora-test-"_s << false;
        QTest::newRow("of Muxora") << u"muxora-agent-test-"_s << true;
    }
    void lendsTheAgent()
    {
        QFETCH(QString, name);
        QFETCH(bool, told);
        serve({"secret"});
        QLocalServer agent;
        QVERIFY(agent.listen(name + QUuid::createUuid().toString(QUuid::WithoutBraces)));
        QByteArrayList messages;
        connect(&agent, &QLocalServer::newConnection, this, [&] {
            QLocalSocket* socket = agent.nextPendingConnection();
            const auto answer = [&, socket] {
                if (!socket->bytesAvailable())
                    return;
                messages << socket->readAll();
                const bool first = messages.last().contains("session-bind@openssh.com");
                socket->write(first ? QByteArray::fromHex("0000000106") : messages.last() + " world");
            };
            connect(socket, &QLocalSocket::readyRead, this, answer);
            answer(); // Some may be there already.
        });
        configure("ForwardAgent " + agent.fullServerName().replace(u'\\', u'/').toUtf8());
        Client client(target(), {yes, {{u"secret"_s}}});
        client.transport().write("agent\r");
        QTRY_VERIFY(client.output().contains("answer hello world"));
        client.transport().write("agent\r");
        QTRY_COMPARE(client.output().count("answer hello world"), 2);
        QCOMPARE(messages.size(), told ? 4 : 2);
        if (told) {
            QVERIFY(messages.first().endsWith('\1'));
            QCOMPARE(messages.at(2), messages.first()); // It is the same server.
        }
    }

    // The program on the server names what it was told, and the X server gets
    // what it knows, here nothing.
    void showsGraphicalPrograms()
    {
        serve({"secret"});
        QTcpServer display;
        QByteArray shown;
        listenAsDisplay(display, shown);
        configure("ForwardX11 yes\nForwardX11Trusted yes");
        Client client(target(), {yes, {{u"secret"_s}}});
        client.transport().write("cookie\r");
        static const QRegularExpression named(u"cookie ([0-9a-f]{32})\r"_s);
        QTRY_VERIFY(named.match(QString::fromUtf8(client.output())).hasMatch());
        const QByteArray cookie = named.match(QString::fromUtf8(client.output())).captured(1).toUtf8();
        client.transport().write("x11 " + cookie + '\r');
        QTRY_VERIFY(client.output().contains("answer world"));
        QCOMPARE(shown, QByteArray::fromHex("6c000b000000000000000000") + "hello");
    }

    void letsNobodyInWithoutBeingAsked_data()
    {
        QTest::addColumn<QByteArray>("command");
        QTest::newRow("agent") << QByteArray("agent");
        QTest::newRow("X11") << QByteArray("x11 00112233445566778899aabbccddeeff");
    }
    void letsNobodyInWithoutBeingAsked()
    {
        QFETCH(QByteArray, command);
        serve({"secret"});
        Client client(target(), {yes, {{u"secret"_s}}});
        client.transport().write(command + '\r');
        QTRY_VERIFY(client.output().contains("refused"));
    }

    // The program shows the reason that it gets in the terminal.
    void tellsProgramsWhyNothingShowsThem()
    {
        serve({"secret"});
        QTcpServer display;
        QByteArray shown;
        listenAsDisplay(display, shown);
        configure("ForwardX11 yes\nForwardX11Trusted yes");
        Client client(target(), {yes, {{u"secret"_s}}});
        client.transport().write("cookie\r");
        static const QRegularExpression named(u"cookie ([0-9a-f]{32})\r"_s);
        QTRY_VERIFY(named.match(QString::fromUtf8(client.output())).hasMatch());
        display.close();
        client.transport().write("x11 " + named.match(QString::fromUtf8(client.output())).captured(1).toUtf8() + '\r');
        QTRY_VERIFY(client.output().contains("There is no X server"));
    }

    void showsNothingForAWrongCookie()
    {
        serve({"secret"});
        QTcpServer display;
        QByteArray shown;
        listenAsDisplay(display, shown);
        configure("ForwardX11 yes\nForwardX11Trusted yes");
        Client client(target(), {yes, {{u"secret"_s}}});
        client.transport().write("x11 00112233445566778899aabbccddeeff\rhere\r");
        QTRY_VERIFY(client.output().contains("[here]"));
        QTest::qWait(100);
        QVERIFY(shown.isEmpty());
    }

    void tellsWhenNothingShowsWindows()
    {
        serve({"secret"});
        X11Server::setUp({.display = u"127.0.0.1:"_s + QString::number(freePort() - 6000)});
        configure("ForwardX11 yes");
        Client client(target(), {yes, {{u"secret"_s}}});
        QTRY_VERIFY(client.output().contains("needs an X server"));
    }

    void movesMuchData()
    {
        serve({"secret"});
        Client client(target(), {yes, QStringList{u"secret"_s}});
        QTRY_VERIFY(client.output().contains("size"));
        // Far more than is kept waiting or goes out before the next line.
        const QByteArray line(30'000'000, 'y');
        QVERIFY(client.transport().write(line + '\r'));
        QVERIFY(!client.transport().write("too much"));
        QTRY_VERIFY_WITH_TIMEOUT(client.output().contains("\r\n30000000\r\n"), 20'000);
        QVERIFY(client.transport().write("flood 20000000\r"));
        QTRY_VERIFY_WITH_TIMEOUT(client.output().contains("done"), 20'000);
        QVERIFY(client.output().count('x') >= 20'000'000);
    }

    void tellsWhenTheConnectionIsLost()
    {
        serve({"secret"});
        Client client(target(), {yes, QStringList{u"secret"_s}});
        QTRY_VERIFY(client.output().contains("size"));
        client.transport().write("drop\r");
        QTRY_VERIFY(client.ended());
        QVERIFY(!client.ended()->exitCode);
        QVERIFY(client.ended()->error.contains(u"127.0.0.1"_s));
        QCOMPARE(client.ended()->network, TransportEnd::Network::Lost);
    }

    // As when a cable is pulled: the connection looks as if it were there.
    void noticesAServerThatFellSilent()
    {
        serve({"secret"});
        configure("ServerAliveInterval 1\nServerAliveCountMax 1\n");
        Client client(target(), {yes, QStringList{u"secret"_s}});
        QTRY_VERIFY(client.output().contains("size"));
        // Longer than it takes to give up on a silent one.
        QTest::qWait(3500);
        QVERIFY(!client.ended());
        client.transport().write("freeze\r");
        QTRY_VERIFY_WITH_TIMEOUT(client.ended(), 15'000);
        QCOMPARE(client.ended()->network, TransportEnd::Network::Lost);
    }

    void tellsWhenNobodyListens()
    {
        serve({"secret"});
        const SshTarget gone = target();
        server_.reset();
        Client client(gone);
        QTRY_VERIFY(client.ended());
        QVERIFY(client.ended()->error.contains(u"127.0.0.1"_s));
        QCOMPARE(client.ended()->network, TransportEnd::Network::Unreachable);
    }

    void endsAtAnyTime()
    {
        serve({"secret"});
        for (const bool answered : {false, true}) {
            Client client(target(), answered ? std::deque<Client::Answer>{QStringList{u"secret"_s}} : std::deque<Client::Answer>{yes});
            QTRY_VERIFY(answered ? client.output().contains("size") : client.questions().size() == 2);
            client.transport().close();
            QTRY_VERIFY(client.ended());
            const QByteArray before = client.output();
            client.leave();
            QCOMPARE(client.output(), before);
        }
        Client atOnce(target());
        atOnce.leave();
        QVERIFY(!atOnce.ended());
    }

    void leavesNoSocketsBehind()
    {
        serve({"secret"});
        Client first(target(), {yes, QStringList{u"secret"_s}});
        QTRY_VERIFY(first.output().contains("size"));
        const auto handles = [] {
            DWORD count = 0;
            GetProcessHandleCount(GetCurrentProcess(), &count);
            return int(count);
        };
        const int before = handles();
        constexpr int connections = 40;
        for (int i = 0; i < connections; ++i) {
            Client client(target(QString::number(i)), {QStringList{u"secret"_s}});
            QTRY_VERIFY(client.output().contains("size"));
        }
        // The server keeps one for the thread of each connection.
        QTRY_VERIFY2(handles() - before < connections * 3 / 2, qPrintable(QString::number(handles() - before)));
    }

    void servesManyAtOnce()
    {
        SshTestServer::Accepts accepts;
        accepts.publicKey = makeKey(u"id_ed25519"_s);
        serve(accepts);
        configure("StrictHostKeyChecking no\n");
        Client first(target(), {yes});
        QTRY_VERIFY(first.output().contains("size"));
        std::vector<std::unique_ptr<Client>> clients;
        for (int i = 0; i < 150; ++i)
            clients.push_back(std::make_unique<Client>(target(QString::number(i))));
        for (const auto& client : clients) {
            QTRY_VERIFY_WITH_TIMEOUT(client->output().contains("size") || client->ended(), 30'000);
            QCOMPARE(client->ended() ? client->ended()->error : QString(), QString());
        }
        for (size_t i = 0; i < clients.size(); ++i)
            clients[i]->transport().write("number " + QByteArray::number(i) + '\r');
        for (size_t i = 0; i < clients.size(); ++i)
            QTRY_VERIFY(clients[i]->output().contains("[number " + QByteArray::number(i) + ']'));
    }

private:
    void listenAsDisplay(QTcpServer& display, QByteArray& shown)
    {
        QVERIFY(display.listen(QHostAddress::LocalHost));
        connect(&display, &QTcpServer::newConnection, this, [&] {
            QTcpSocket* socket = display.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, this, [socket, &shown] {
                shown += socket->readAll();
                if (shown.endsWith("hello"))
                    socket->write("world");
            });
        });
        X11Server::setUp({.display = u"127.0.0.1:"_s + QString::number(display.serverPort() - 6000)});
    }
    // Those the user trusts that a test server could be, as the user may
    // connect to others meanwhile.
    static QByteArrayList userServers()
    {
        QByteArrayList servers;
        QFile file(QDir::homePath() + u"/.ssh/known_hosts"_s);
        if (file.open(QIODevice::ReadOnly)) {
            for (const QByteArray& line : file.readAll().split('\n')) {
                if (line.startsWith("[127.0.0.1]:"))
                    servers << line;
            }
        }
        return servers;
    }
    void serve(const SshTestServer::Accepts& accepts)
    {
        server_ = std::make_unique<SshTestServer>(directory_->filePath(u"host_key"_s), accepts);
    }
    // Another user makes for another connection.
    SshTarget target(const QString& user = u"me"_s) const
    {
        SshTarget target;
        target.host = u"127.0.0.1"_s;
        target.user = user;
        target.port = server_->port();
        target.directory = directory_->path();
        return target;
    }
    static quint16 freePort()
    {
        QTcpServer server;
        server.listen(QHostAddress::LocalHost);
        return server.serverPort();
    }
    void configure(const QByteArray& text)
    {
        QFile file(directory_->filePath(u"config"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("IdentityAgent none\n" + text); // The user's keys are not for tests.
    }
    // Returns the public part.
    QByteArray makeKey(const QString& name, const char* passphrase = nullptr)
    {
        ssh_key key = nullptr;
        ssh_pki_generate(SSH_KEYTYPE_ED25519, 0, &key);
        ssh_pki_export_privkey_file(key, passphrase, nullptr, nullptr, directory_->filePath(name).toLocal8Bit());
        char* text = nullptr;
        ssh_pki_export_pubkey_base64(key, &text);
        const QByteArray result(text);
        ssh_string_free_char(text);
        ssh_key_free(key);
        return result;
    }

    QByteArrayList userServers_;
    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<SshTestServer> server_;
};

QTEST_GUILESS_MAIN(SshShellTransportTest)
#include "ssh_shell_transport_test.moc"
