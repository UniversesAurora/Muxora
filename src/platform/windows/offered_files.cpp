#include "offered_files.hpp"

#include "files/local_files.hpp"

#include <qt_windows.h>
#include <ole2.h>
#include <shldisp.h>
#include <shlobj.h>
#include <wrl/implements.h>

#include <QCoreApplication>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <span>
#include <thread>
#include <vector>

namespace muxora {
namespace {

using namespace Microsoft::WRL;

struct File {
    FilePath path;
    QString name; // Below where it is let go.
    FileInfo info;
};

CLIPFORMAT format(const wchar_t* name)
{
    return CLIPFORMAT(RegisterClipboardFormatW(name));
}
const CLIPFORMAT descriptor = format(CFSTR_FILEDESCRIPTORW);
const CLIPFORMAT contents = format(CFSTR_FILECONTENTS);

HRESULT toMedium(const void* data, size_t size, STGMEDIUM* medium)
{
    medium->hGlobal = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!medium->hGlobal)
        return E_OUTOFMEMORY;
    memcpy(GlobalLock(medium->hGlobal), data, size);
    GlobalUnlock(medium->hGlobal);
    medium->tymed = TYMED_HGLOBAL;
    return S_OK;
}

// What the streams and the object they are from have in common.
struct Offer {
    Offer(OfferedFiles offered, std::shared_ptr<const std::atomic<bool>> wanted)
        : files(std::move(offered)), wanted(std::move(wanted))
    {
    }

    std::shared_ptr<FileSystem> open()
    {
        // The one that shows the files, as it is there already. A further one may
        // have to ask the user, who cannot answer while a program that takes the
        // files does not let go of the mouse.
        FileError error;
        auto system = files.place->open({}, &error);
        if (!system)
            files.failed(error.text);
        return system;
    }

    // Also what is in the folders. Links to folders stay out, as they may lead
    // round in a circle.
    bool add(FileSystem& from, const FilePath& path, const QString& name, const FileInfo& info, FileError* error)
    {
        list.append(File{path, name, info});
        if (info.kind != FileInfo::Kind::Directory)
            return true;
        QList<FileInfo> inside;
        const LocalFiles names;
        return from.list(path, [&](const QList<FileInfo>& part) { inside += part; return true; }, error)
            && std::ranges::all_of(inside, [&](FileInfo& child) {
                   const FilePath at = path.child(child.name);
                   if (child.kind == FileInfo::Kind::Link) {
                       const std::optional<FileInfo> target = from.stat(at, true, error);
                       if (!target) // It leads nowhere.
                           return error->kind == FileError::Kind::NotFound;
                       if (target->kind == FileInfo::Kind::Directory)
                           return true;
                       child.kind = target->kind;
                       child.size = target->size;
                   }
                   if (child.kind != FileInfo::Kind::File && child.kind != FileInfo::Kind::Directory)
                       return true;
                   return add(from, at, name + u'\\' + QString::fromUtf8(names.nameFor(child.name)), child, error);
               });
    }

    // Several may ask at once, each on a thread of its own.
    std::optional<QList<File>> find()
    {
        const std::scoped_lock lock(mutex);
        if (found)
            return list;
        list.clear();
        const auto name = [](const FileInfo& file) { return QString::fromUtf8(LocalFiles().nameFor(file.name)); };
        if (!*wanted) {
            for (const FileInfo& file : files.files)
                list.append(File{files.folder.child(file.name), name(file), file});
            return list;
        }
        const auto from = open();
        if (!from)
            return {};
        FileError error;
        found = std::ranges::all_of(files.files, [&](const FileInfo& file) {
            const FilePath path = files.folder.child(file.name);
            const std::optional<FileInfo> info = from->stat(path, true, &error);
            return info && add(*from, path, name(file), *info, &error);
        });
        if (found)
            return list;
        files.failed(error.text);
        return {};
    }

    const OfferedFiles files;
    const std::shared_ptr<const std::atomic<bool>> wanted;
    std::mutex mutex; // For what follows.
    QList<File> list;
    bool found = false;
};

// One file, read as it is asked for.
class Content final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, ChainInterfaces<IStream, ISequentialStream>> {
public:
    Content(std::shared_ptr<Offer> offer, const File& file)
        : offer_(std::move(offer)), file_(file)
    {
    }

    STDMETHODIMP Read(void* to, ULONG size, ULONG* read) override
    {
        ULONG done = 0;
        FileError error;
        if (!reader_) {
            const auto from = offer_->open();
            if (from && !(reader_ = from->read(file_.path, at_, &error)))
                offer_->files.failed(error.text);
        }
        // Less than was asked for would be taken for the end.
        while (reader_ && done < size) {
            const qint64 more = reader_->read(std::span(static_cast<char*>(to) + done, size - done), &error);
            if (more == 0)
                break;
            if (more < 0) {
                offer_->files.failed(error.text);
                reader_.reset();
                break;
            }
            done += ULONG(more);
        }
        at_ += done;
        if (read)
            *read = done;
        return !reader_ ? STG_E_READFAULT : done < size ? S_FALSE : S_OK;
    }
    STDMETHODIMP Seek(LARGE_INTEGER move, DWORD from, ULARGE_INTEGER* now) override
    {
        const quint64 to = quint64(move.QuadPart) + (from == STREAM_SEEK_CUR ? at_ : from == STREAM_SEEK_END ? file_.info.size : 0);
        if (to != at_)
            reader_.reset();
        at_ = to;
        if (now)
            now->QuadPart = at_;
        return S_OK;
    }
    STDMETHODIMP Stat(STATSTG* stat, DWORD) override
    {
        *stat = {.type = STGTY_STREAM, .cbSize = {.QuadPart = file_.info.size}, .grfMode = STGM_READ};
        return S_OK;
    }
    STDMETHODIMP Write(const void*, ULONG, ULONG*) override { return STG_E_ACCESSDENIED; }
    STDMETHODIMP SetSize(ULARGE_INTEGER) override { return STG_E_ACCESSDENIED; }
    STDMETHODIMP CopyTo(IStream*, ULARGE_INTEGER, ULARGE_INTEGER*, ULARGE_INTEGER*) override { return E_NOTIMPL; }
    STDMETHODIMP Commit(DWORD) override { return S_OK; }
    STDMETHODIMP Revert() override { return E_NOTIMPL; }
    STDMETHODIMP LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return E_NOTIMPL; }
    STDMETHODIMP UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return E_NOTIMPL; }
    STDMETHODIMP Clone(IStream**) override { return E_NOTIMPL; }

private:
    const std::shared_ptr<Offer> offer_;
    const File file_;
    std::unique_ptr<FileReader> reader_;
    quint64 at_ = 0;
};

class Data final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IDataObject, IDataObjectAsyncCapability> {
public:
    Data(OfferedFiles files, std::shared_ptr<const std::atomic<bool>> wanted)
        : own_(format(reinterpret_cast<const wchar_t*>(files.type.utf16())))
        , offer_(std::make_shared<Offer>(std::move(files), std::move(wanted)))
    {
    }

    STDMETHODIMP QueryGetData(FORMATETC* wanted) override
    {
        const bool there = wanted->cfFormat == contents ? wanted->tymed & TYMED_ISTREAM
                                                        : (wanted->cfFormat == own_ || wanted->cfFormat == descriptor) && wanted->tymed & TYMED_HGLOBAL;
        return there ? S_OK : DV_E_FORMATETC;
    }
    STDMETHODIMP GetData(FORMATETC* wanted, STGMEDIUM* medium) override
    {
        *medium = {};
        if (const HRESULT there = QueryGetData(wanted); there != S_OK)
            return there;
        if (wanted->cfFormat == own_)
            return toMedium(offer_->files.data.constData(), size_t(offer_->files.data.size()), medium);
        const std::optional<QList<File>> list = offer_->find();
        if (!list)
            return E_FAIL;
        if (wanted->cfFormat == descriptor)
            return describe(*list, medium);
        if (wanted->lindex < 0 || wanted->lindex >= list->size())
            return DV_E_LINDEX;
        medium->tymed = TYMED_ISTREAM;
        medium->pstm = Make<Content>(offer_, list->at(wanted->lindex)).Detach();
        return S_OK;
    }
    STDMETHODIMP EnumFormatEtc(DWORD direction, IEnumFORMATETC** formats) override
    {
        if (direction != DATADIR_GET)
            return E_NOTIMPL;
        const FORMATETC all[] = {{own_, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL},
                                 {descriptor, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL},
                                 {contents, nullptr, DVASPECT_CONTENT, -1, TYMED_ISTREAM}};
        return SHCreateStdEnumFmtEtc(UINT(std::size(all)), all, formats);
    }
    STDMETHODIMP GetDataHere(FORMATETC*, STGMEDIUM*) override { return E_NOTIMPL; }
    STDMETHODIMP GetCanonicalFormatEtc(FORMATETC*, FORMATETC* out) override
    {
        out->ptd = nullptr;
        return DATA_S_SAMEFORMATETC;
    }
    STDMETHODIMP SetData(FORMATETC*, STGMEDIUM*, BOOL) override { return E_NOTIMPL; }
    STDMETHODIMP DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override { return OLE_E_ADVISENOTSUPPORTED; }
    STDMETHODIMP DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }
    STDMETHODIMP EnumDAdvise(IEnumSTATDATA**) override { return OLE_E_ADVISENOTSUPPORTED; }

    // The one who takes the files may do so in the background, and lets go of
    // the mouse meanwhile.
    STDMETHODIMP SetAsyncMode(BOOL) override { return S_OK; }
    STDMETHODIMP GetAsyncMode(BOOL* is) override
    {
        *is = TRUE;
        return S_OK;
    }
    STDMETHODIMP StartOperation(IBindCtx*) override
    {
        running_ = true;
        return S_OK;
    }
    STDMETHODIMP InOperation(BOOL* is) override
    {
        *is = running_;
        return S_OK;
    }
    STDMETHODIMP EndOperation(HRESULT, IBindCtx*, DWORD) override
    {
        running_ = false;
        return S_OK;
    }

private:
    HRESULT describe(const QList<File>& list, STGMEDIUM* medium) const
    {
        std::vector<char> bytes(offsetof(FILEGROUPDESCRIPTORW, fgd) + sizeof(FILEDESCRIPTORW) * size_t(list.size()));
        auto* group = reinterpret_cast<FILEGROUPDESCRIPTORW*>(bytes.data());
        group->cItems = UINT(list.size());
        for (qsizetype i = 0; i < list.size(); ++i) {
            const auto& [path, name, info] = list[i];
            FILEDESCRIPTORW& file = group->fgd[i];
            if (name.size() >= qsizetype(std::size(file.cFileName))) {
                offer_->files.failed(QCoreApplication::translate("Muxora", "The name is too long: %1").arg(name));
                return E_FAIL;
            }
            name.toWCharArray(file.cFileName);
            const bool folder = info.kind == FileInfo::Kind::Directory;
            file.dwFlags = FD_UNICODE | FD_ATTRIBUTES | FD_PROGRESSUI | (folder ? 0 : FD_FILESIZE) | (info.modified ? FD_WRITESTIME : 0);
            file.dwFileAttributes = folder ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
            file.nFileSizeHigh = DWORD(info.size >> 32);
            file.nFileSizeLow = DWORD(info.size);
            if (info.modified) {
                const quint64 time = quint64(*info.modified + 11'644'473'600) * 10'000'000; // From 1601 on.
                file.ftLastWriteTime = {DWORD(time), DWORD(time >> 32)};
            }
        }
        return toMedium(bytes.data(), bytes.size(), medium);
    }

    const CLIPFORMAT own_;
    const std::shared_ptr<Offer> offer_;
    std::atomic<bool> running_ = false;
};

class Source final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IDropSource> {
public:
    explicit Source(std::shared_ptr<std::atomic<bool>> letGo)
        : letGo_(std::move(letGo))
    {
    }
    STDMETHODIMP QueryContinueDrag(BOOL escape, DWORD keys) override
    {
        if (escape)
            return DRAGDROP_S_CANCEL;
        if (keys & MK_LBUTTON)
            return S_OK;
        *letGo_ = true;
        return DRAGDROP_S_DROP;
    }
    STDMETHODIMP GiveFeedback(DWORD) override { return DRAGDROP_S_USEDEFAULTCURSORS; }

private:
    const std::shared_ptr<std::atomic<bool>> letGo_;
};

} // namespace

// It lives outside of the thread of the windows, which waits for no server
// then: calls from other programs arrive on threads that the system has for it.
ComPtr<IDataObject> dataObject(OfferedFiles files, std::shared_ptr<const std::atomic<bool>> wanted)
{
    static const auto stays = [] {
        CO_MTA_USAGE_COOKIE cookie = nullptr;
        CoIncrementMTAUsage(&cookie);
        return cookie;
    }();
    Q_UNUSED(stays);
    ComPtr<IAgileReference> reference;
    std::thread([&] {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const ComPtr<Data> data = Make<Data>(std::move(files), std::move(wanted));
        RoGetAgileReference(AGILEREFERENCE_DEFAULT, __uuidof(IDataObject), static_cast<IDataObject*>(data.Get()), &reference);
        CoUninitialize();
    }).join();
    ComPtr<IDataObject> here;
    reference->Resolve(IID_PPV_ARGS(&here));
    return here;
}

void dragFiles(OfferedFiles files)
{
    DWORD effect = DROPEFFECT_NONE;
    const auto letGo = std::make_shared<std::atomic<bool>>(false);
    DoDragDrop(dataObject(std::move(files), letGo).Get(), Make<Source>(letGo).Get(), DROPEFFECT_COPY, &effect);
}

void filesToClipboard(OfferedFiles files)
{
    OleSetClipboard(dataObject(std::move(files), std::make_shared<std::atomic<bool>>(true)).Get());
}

} // namespace muxora
