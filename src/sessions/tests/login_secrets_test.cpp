// SPDX-License-Identifier: MIT
#include "sessions/login_secrets.hpp"

#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;

namespace {

class Store final : public SecretStore {
public:
    explicit Store(QHash<QString, QString>& kept) : kept_(kept) {}
    [[nodiscard]] std::optional<QString> read(const QString& name, QString*) const override
    {
        return kept_.contains(name) ? std::optional(kept_[name]) : std::nullopt;
    }
    bool write(const QString& name, const QString& secret, QString*) override
    {
        kept_[name] = secret;
        return true;
    }
    void remove(const QString& name) override { kept_.remove(name); }

private:
    QHash<QString, QString>& kept_;
};

} // namespace

class LoginSecretsTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        kept_.clear();
        secrets_.emplace(std::make_unique<Store>(kept_));
    }

    void knowsThemWhileSomebodyHoldsThem()
    {
        std::optional<LoginSecrets::Held> first(std::in_place);
        std::optional<LoginSecrets::Held> second(std::in_place);
        secrets_->hold(u"a"_s, u"one"_s, false, *first);
        QCOMPARE(secrets_->find(u"a"_s, *second), u"one"_s);
        QVERIFY(!secrets_->find(u"b"_s, *second));
        first.reset();
        LoginSecrets::Held third;
        QCOMPARE(secrets_->find(u"a"_s, third), u"one"_s);
        second.reset();
        third.clear();
        QVERIFY(!secrets_->find(u"a"_s, third));
        QVERIFY(kept_.isEmpty());
    }

    void givesRefusedOnesToNobody()
    {
        kept_[u"a"_s] = u"old"_s;
        LoginSecrets::Held held;
        QCOMPARE(secrets_->find(u"a"_s, held), u"old"_s);
        secrets_->refuse(u"a"_s, u"old"_s);
        QVERIFY(!secrets_->find(u"a"_s, held));
        QCOMPARE(kept_[u"a"_s], u"old"_s); // The server may take it again another day.
        secrets_->hold(u"a"_s, u"new"_s, true, held);
        // The verdict on what another terminal tried comes late.
        secrets_->refuse(u"a"_s, u"old"_s);
        QCOMPARE(secrets_->find(u"a"_s, held), u"new"_s);
    }

    void savesWhatIsAccepted()
    {
        kept_[u"a"_s] = u"old"_s;
        LoginSecrets::Held held;
        QString error;
        secrets_->hold(u"a"_s, u"new"_s, true, held);
        QVERIFY(secrets_->accept(u"a"_s, u"old"_s, &error)); // Of another terminal.
        QCOMPARE(kept_[u"a"_s], u"old"_s);
        // Also when it takes a second login, which finds it by itself.
        QCOMPARE(secrets_->find(u"a"_s, held), u"new"_s);
        QVERIFY(secrets_->accept(u"a"_s, u"new"_s, &error));
        QCOMPARE(kept_[u"a"_s], u"new"_s);
        secrets_->hold(u"a"_s, u"once"_s, false, held);
        QVERIFY(secrets_->accept(u"a"_s, u"once"_s, &error));
        QVERIFY(kept_.isEmpty());
    }

private:
    QHash<QString, QString> kept_;
    std::optional<LoginSecrets> secrets_;
};

QTEST_GUILESS_MAIN(LoginSecretsTest)
#include "login_secrets_test.moc"
