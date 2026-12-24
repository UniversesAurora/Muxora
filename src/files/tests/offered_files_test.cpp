#include "files/local_files.hpp"
#include "platform/windows/offered_files.hpp"

#include <qt_windows.h>
#include <shlobj.h>

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

using namespace muxora;
using namespace Qt::StringLiterals;
using Microsoft::WRL::ComPtr;

namespace {

class CountingPlace final : public FilePlace {
public:
    QString id() const override { return u"server"_s; }
    bool isServer() const override { return true; }
    std::shared_ptr<FileSystem> open(const std::stop_token&, FileError*) override
    {
        ++opened;
        return std::make_shared<LocalFiles>();
    }
    std::atomic<int> opened = 0;
};

} // namespace

// The folders of Windows' own shell take the files, as Explorer does it.
class OfferedFilesTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QVERIFY(SUCCEEDED(OleInitialize(nullptr))); }
    void cleanupTestCase() { OleUninitialize(); }
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(QDir(directory_->path()).mkpath(u"from/folder/deep"_s) && QDir(directory_->path()).mkpath(u"to"_s));
        failed_.clear();
        place_ = std::make_shared<CountingPlace>();
        letGo_ = std::make_shared<std::atomic<bool>>(false);
    }

    void arriveInAFolder()
    {
        QByteArray large(3'000'000, '\0');
        for (qsizetype i = 0; i < large.size(); ++i)
            large[i] = char(i * 7 + i / 251);
        put(u"from/large"_s, large);
        put(u"from/folder/deep/ä b.txt"_s, "text");
        put(u"from/folder/empty"_s, {});
        dropAll({"large", "folder"});
        QTRY_COMPARE(read(u"to/folder/deep/ä b.txt"_s), "text");
        QTRY_VERIFY(read(u"to/large"_s) == large);
        QTRY_VERIFY(QFile::exists(directory_->filePath(u"to/folder/empty"_s)));
        QCOMPARE(failed_, QStringList());
    }

    void linksDoNotLeadInACircle()
    {
        put(u"from/folder/file"_s, "text");
        const QString link = QDir::toNativeSeparators(directory_->filePath(u"from/folder/round"_s));
        QProcess::execute(u"cmd"_s, {u"/c"_s, u"mklink"_s, u"/J"_s, link, QDir::toNativeSeparators(directory_->filePath(u"from"_s))});
        QVERIFY(QFileInfo::exists(link));
        dropAll({"folder"});
        QTRY_COMPARE(read(u"to/folder/file"_s), "text");
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"to/folder/round"_s)));
        QCOMPARE(failed_, QStringList());
    }

    void sayWhyTheyDoNot()
    {
        const auto data = offered({"none"});
        *letGo_ = true;
        FORMATETC wanted{CLIPFORMAT(RegisterClipboardFormatW(CFSTR_FILEDESCRIPTORW)), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        STGMEDIUM medium{};
        QVERIFY(FAILED(data->GetData(&wanted, &medium)));
        QCOMPARE(failed_.size(), 1);
    }

private:
    ComPtr<IDataObject> offered(const QList<QByteArray>& names)
    {
        QList<FileInfo> files;
        for (const QByteArray& name : names)
            files << FileInfo{.name = name};
        return dataObject({place_, LocalFiles::path(directory_->filePath(u"from"_s)), files, u"application/x-muxora-test"_s, "own",
                           [this](const QString& text) { failed_ << text; }}, letGo_);
    }
    void dropAll(const QList<QByteArray>& names)
    {
        const auto data = offered(names);
        const QString to = QDir::toNativeSeparators(directory_->filePath(u"to"_s));
        ComPtr<IShellItem> folder;
        QVERIFY(SUCCEEDED(SHCreateItemFromParsingName(reinterpret_cast<const wchar_t*>(to.utf16()), nullptr, IID_PPV_ARGS(&folder))));
        ComPtr<IDropTarget> target;
        QVERIFY(SUCCEEDED(folder->BindToHandler(nullptr, BHID_SFUIObject, IID_PPV_ARGS(&target))));
        DWORD effect = DROPEFFECT_COPY;
        QVERIFY(SUCCEEDED(target->DragEnter(data.Get(), MK_LBUTTON, {}, &effect)));
        QCOMPARE(effect, DWORD(DROPEFFECT_COPY));
        QCOMPARE(place_->opened.load(), 0); // The mouse only passes.
        *letGo_ = true;
        QVERIFY(SUCCEEDED(target->Drop(data.Get(), MK_LBUTTON, {}, &effect)));
    }
    void put(const QString& name, const QByteArray& content)
    {
        QFile file(directory_->filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(content) == content.size());
    }
    QByteArray read(const QString& name) const
    {
        QFile file(directory_->filePath(name));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    std::unique_ptr<QTemporaryDir> directory_;
    QStringList failed_;
    std::shared_ptr<std::atomic<bool>> letGo_;
    std::shared_ptr<CountingPlace> place_;
};

QTEST_GUILESS_MAIN(OfferedFilesTest)
#include "offered_files_test.moc"
