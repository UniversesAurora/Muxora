#include "files/directory_compare.hpp"
#include "files/local_files.hpp"
#include "folder_link.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

using namespace muxora;
using namespace Qt::StringLiterals;
using Direction = CompareOptions::Direction;
using By = CompareOptions::By;
using Action = CompareStep::Action;

namespace {

struct FileSystemOfAServer : LocalFiles {
    QByteArray nameKey(const QByteArray& name) const override { return name; }
};

} // namespace

class DirectoryCompareTest : public QObject {
    Q_OBJECT

private slots:
#ifdef Q_OS_WIN
    // There, one of them would be copied over the other and then removed.
    void namesOfWindowsDifferOnlyByMoreThanCase()
    {
        QTemporaryDir a, b;
        QVERIFY(QDir(a.path()).mkpath(u"README"_s) && QDir(b.path()).mkpath(u"readme"_s));
        FileSystemOfAServer server;
        LocalFiles files;
        FileError error;
        const auto steps = compareDirectories(server, files, LocalFiles::path(a.path()), LocalFiles::path(b.path()),
                                              {.removeExtra = true}, {}, {}, &error);
        QVERIFY(steps && steps->isEmpty());
    }
#endif

    // What is left out on one side is not missing there.
    void linksKeepWhatHasTheirNameOnTheOtherSide()
    {
        QTemporaryDir a, b, elsewhere;
        QVERIFY(QDir(b.path()).mkpath(u"link/folder"_s) && QDir(b.path()).mkpath(u"extra"_s));
        QVERIFY(linkFolder(a.filePath(u"link"_s), elsewhere.path()));
        LocalFiles files;
        FileError error;
        const auto steps = compareDirectories(files, files, LocalFiles::path(a.path()), LocalFiles::path(b.path()),
                                              {.removeExtra = true}, {}, {}, &error);
        QVERIFY(steps);
        QCOMPARE(steps->size(), 1);
        QCOMPARE(steps->first().path, "extra");
    }

    void compare_data()
    {
        QTest::addColumn<QByteArray>("left");
        QTest::addColumn<QByteArray>("right");
        QTest::addColumn<CompareOptions>("options");
        QTest::addColumn<QByteArray>("expected");

        // path:size:seconds, relative to a fixed time. A trailing slash makes a folder.
        QTest::newRow("update") << "a:1:2 b:1:1 c:2:0 d"_ba << "a b c:1:3 e"_ba
            << CompareOptions{} << ">a >d"_ba;
        QTest::newRow("other way") << "a b c"_ba << "b:1:2 c:1:1 d"_ba
            << CompareOptions{Direction::ToLeft, By::Time, true} << "-L:a <b <d"_ba;
        QTest::newRow("size alone") << "a:2 b:1:4"_ba << "a:1:5 b c/d"_ba
            << CompareOptions{Direction::ToRight, By::Size, true} << ">a -R:c"_ba;
        QTest::newRow("time then size") << "a:2 b:1:4 c:2"_ba << "a b c:1:5"_ba
            << CompareOptions{Direction::ToRight, By::Either} << ">a >b"_ba;
        QTest::newRow("both") << "z/q x/a x/b:2 m:1:2 file/ tmp.filepart"_ba << "x/b x/c m file a/b/c"_ba
            << CompareOptions{Direction::Both, By::Either, true} << "<a ?file >m >x/a ?x/b <x/c >z"_ba;
        QTest::newRow("newest") << "a b:1:3 c:2"_ba << "a:1:2 b c"_ba
            << CompareOptions{Direction::Both, By::Time} << "<a >b"_ba;
        QTest::newRow("no direction by size") << "a:2"_ba << "a:1:5"_ba
            << CompareOptions{Direction::Both, By::Size} << "?a"_ba;
        QTest::newRow("same") << "a/b:1:1"_ba << "a/b"_ba << CompareOptions{} << ""_ba;
    }

    void compare()
    {
        QFETCH(QByteArray, left);
        QFETCH(QByteArray, right);
        QFETCH(CompareOptions, options);
        QFETCH(QByteArray, expected);
        QTemporaryDir a, b;
        QVERIFY(a.isValid() && b.isValid());
        LocalFiles source, target;
        FileError error;
        const auto make = [&](const QTemporaryDir& root, const QByteArray& tree) {
            for (const auto& item : tree.split(' ')) {
                const auto fields = item.split(':');
                const QString path = root.filePath(QString::fromUtf8(fields.first()));
                if (path.endsWith(u'/')) {
                    QVERIFY(QDir().mkpath(path));
                    continue;
                }
                QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
                QFile file(path);
                QVERIFY(file.open(QIODevice::WriteOnly));
                QVERIFY(file.resize(fields.value(1, "1").toInt()));
                file.close();
                QVERIFY(source.setModified(LocalFiles::path(path), 1'000'000'000 + fields.value(2).toInt(), &error));
            }
        };
        make(a, left);
        make(b, right);
        const auto steps = compareDirectories(source, target, LocalFiles::path(a.path()), LocalFiles::path(b.path()),
                                              options, {}, {}, &error);
        QVERIFY2(steps.has_value(), qPrintable(error.text));
        QByteArrayList actual;
        for (const auto& step : *steps) {
            switch (step.action) {
            case Action::CopyRight: actual << '>' + step.path; break;
            case Action::CopyLeft: actual << '<' + step.path; break;
            case Action::RemoveRight: actual << "-R:" + step.path; break;
            case Action::RemoveLeft: actual << "-L:" + step.path; break;
            case Action::Conflict: actual << '?' + step.path; break;
            }
        }
        QCOMPARE(actual.join(' '), expected);
    }

    // Excluded files and folders are ignored on both sides and never deleted when removeExtra is set.
    void excludesMatchingFilesAndFoldersOnBothSides()
    {
        QTemporaryDir a, b;
        QVERIFY(a.isValid() && b.isValid());
        const auto put = [](const QTemporaryDir& root, const QString& rel, const QByteArray& data) {
            const QString full = root.filePath(rel);
            QVERIFY(QDir().mkpath(QFileInfo(full).absolutePath()));
            QFile file(full);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(data), data.size());
        };
        put(a, u"keep.txt"_s, "left");
        put(a, u"temp.tmp"_s, "ignore");
        put(a, u".git/HEAD"_s, "ref");
        put(b, u"extra.tmp"_s, "ignore");
        put(b, u"node_modules/pkg/index.js"_s, "pkg");

        LocalFiles files;
        FileError error;
        CompareOptions options;
        options.removeExtra = true;
        options.exclude = u"| *.tmp; .git/; node_modules/"_s;
        const auto steps = compareDirectories(files, files, LocalFiles::path(a.path()), LocalFiles::path(b.path()),
                                              options, {}, {}, &error);
        QVERIFY2(steps.has_value(), qPrintable(error.text));
        QCOMPARE(steps->size(), 1);
        QCOMPARE(steps->first().path, "keep.txt");
        QCOMPARE(steps->first().action, Action::CopyRight);

        // Comparing a subfolder with options.relative evaluates path-scoped exclude masks from the root.
        put(a, u"src/a.o"_s, "obj");
        put(a, u"src/a.cpp"_s, "cpp");
        QVERIFY(QDir().mkpath(b.filePath(u"src"_s)));
        CompareOptions subOptions;
        subOptions.exclude = u"src/*.o"_s;
        subOptions.relative = "src";
        const auto subSteps = compareDirectories(files, files, LocalFiles::path(a.filePath(u"src"_s)),
                                                 LocalFiles::path(b.filePath(u"src"_s)), subOptions, {}, {}, &error);
        QVERIFY2(subSteps.has_value(), qPrintable(error.text));
        QCOMPARE(subSteps->size(), 1);
        QCOMPARE(subSteps->first().path, "a.cpp");
    }

    // What is left out stays, wherever it is and whichever side it is left out on.
    void removesNothingThatIsLeftOut()
    {
        QTemporaryDir a, b;
        const auto put = [](const QTemporaryDir& root, const QString& name, qsizetype size) {
            QVERIFY(QDir().mkpath(QFileInfo(root.filePath(name)).path()));
            QFile file(root.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly) && file.write(QByteArray(size, 'x')) == size);
        };
        put(b, u"mixed/keep.bak"_s, 1);
        put(b, u"mixed/other"_s, 1);
        put(b, u"mixed/all/of/it"_s, 1);
        put(b, u"plain/file"_s, 1);
        put(a, u"big.log"_s, 2000);
        put(b, u"big.log"_s, 500);
        LocalFiles files;
        FileError error;
        const auto steps = compareDirectories(files, files, LocalFiles::path(a.path()), LocalFiles::path(b.path()),
                                              {.removeExtra = true, .exclude = u"*.bak; *.log>1K"_s}, {}, {}, &error);
        QVERIFY2(steps, qPrintable(error.text));
        QByteArrayList removed;
        for (const CompareStep& step : *steps) {
            QCOMPARE(step.action, Action::RemoveRight);
            removed << step.path;
        }
        QCOMPARE(removed, (QByteArrayList{"mixed/all", "mixed/other", "plain"}));
    }
};

QTEST_GUILESS_MAIN(DirectoryCompareTest)
#include "directory_compare_test.moc"
