#include "running_instance.hpp"

#include <QDir>
#include <QTemporaryDir>
#include <QTest>
#include <future>

using namespace Qt::StringLiterals;
using namespace muxora;
using Start = RunningInstance::Start;

class RunningInstanceTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
    }

    // Even when the first one is not ready yet.
    void handsOverToTheFirst()
    {
        RunningInstance first(directory_->path());
        QCOMPARE(first.start({}), Start::First);
        const QStringList arguments{u"muxora"_s, u"--ssh"_s, u"服务器 1"_s};
        auto second = startAnother(arguments);
        QVERIFY(second.wait_for(std::chrono::milliseconds(200)) == std::future_status::timeout);

        QList<std::pair<QStringList, QString>> received;
        first.serve([&](const QStringList& what, const QString& where) { received.append({what, where}); });
        QTRY_VERIFY(second.wait_for(std::chrono::seconds(0)) == std::future_status::ready);
        QCOMPARE(second.get(), Start::HandedOver);
        auto third = startAnother({});
        QTRY_VERIFY(third.wait_for(std::chrono::seconds(0)) == std::future_status::ready);
        QCOMPARE(third.get(), Start::HandedOver);
        QCOMPARE(received.size(), 2);
        QCOMPARE(received.first(), std::pair(arguments, QDir::currentPath()));
    }

    // One that is ending does not answer any more, but gives way.
    void takesThePlaceOfOneThatEnds()
    {
        auto first = std::make_unique<RunningInstance>(directory_->path());
        QCOMPARE(first->start({}), Start::First);
        auto second = startAnother({});
        QVERIFY(second.wait_for(std::chrono::milliseconds(200)) == std::future_status::timeout);
        first.reset();
        QCOMPARE(second.get(), Start::First);
    }

    void saysWhenTheFirstDoesNotAnswer()
    {
        RunningInstance first(directory_->path());
        QCOMPARE(first.start({}), Start::First);
        RunningInstance second(directory_->path());
        QCOMPARE(second.start({}, 200), Start::NoAnswer);
    }

    void leavesOtherDirectoriesAlone()
    {
        RunningInstance first(directory_->filePath(u"a"_s)), second(directory_->filePath(u"b"_s));
        QCOMPARE(first.start({}), Start::First);
        QCOMPARE(second.start({}), Start::First);
    }

private:
    [[nodiscard]] std::future<Start> startAnother(const QStringList& arguments) const
    {
        return std::async(std::launch::async, [path = directory_->path(), arguments] { return RunningInstance(path).start(arguments); });
    }

    std::unique_ptr<QTemporaryDir> directory_;
};

QTEST_GUILESS_MAIN(RunningInstanceTest)
#include "running_instance_test.moc"
