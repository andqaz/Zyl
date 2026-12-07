// Описывает виртуальные папки и файлы Проводнику; получатель сам запрашивает независимые потоки чтения.
#include "ArchiveExport.h"
#include "EntryStream.h"
#include "../Progress/UpdateInputs.h"
#include <wrl.h>
#include <winrt/base.h>
#include <shlobj.h>
#include <map>
using namespace Microsoft::WRL;
struct TransferEntry
{
    std::wstring relative;
    Entry entry;
};
class ArchiveExport final
    : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IDataObject, IDataObjectAsyncCapability, FtmBase>
{
    std::vector<TransferEntry> files;
    fs::path core, archive;
    std::wstring password;
    ComPtr<IDataObject> extra;
    CLIPFORMAT group = (CLIPFORMAT)RegisterClipboardFormatW(CFSTR_FILEDESCRIPTORW),
               contents = (CLIPFORMAT)RegisterClipboardFormatW(CFSTR_FILECONTENTS);
    BOOL async = TRUE;
    std::atomic<bool> active = false;

  public:
    ArchiveExport(const Options &o, const Session &s, std::vector<TransferEntry> items)
        : files(std::move(items)), core(o.home / L"zyl.exe"), archive(s.archive), password(s.password)
    {
    }

    HRESULT Initialize()
    {
        return CreateDataCache(nullptr, CLSID_NULL, IID_IDataObject, reinterpret_cast<void **>(extra.GetAddressOf()));
    }

    ~ArchiveExport()
    {
        SecureZeroMemory(password.data(), password.size() * sizeof(wchar_t));
    }
    HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC *f) override
    {
        if (!f)
            return E_POINTER;
        if (f->cfFormat == group || f->cfFormat == contents)
        {
            if (f->dwAspect != DVASPECT_CONTENT)
                return DV_E_DVASPECT;
            if (f->cfFormat == group)
                return (f->tymed & TYMED_HGLOBAL) ? S_OK : DV_E_TYMED;
            if (!(f->tymed & TYMED_ISTREAM))
                return DV_E_TYMED;
            return f->lindex == -1 || (f->lindex >= 0 && size_t(f->lindex) < files.size()) ? S_OK : DV_E_LINDEX;
        }
        return extra->QueryGetData(f);
    }
    HRESULT STDMETHODCALLTYPE GetData(FORMATETC *f, STGMEDIUM *out) override
    {
        if (!out || !f)
            return E_POINTER;
        *out = {};
        auto hr = QueryGetData(f);
        if (FAILED(hr))
            return hr;
        if (f->cfFormat == group)
        {
            auto bytes = FIELD_OFFSET(FILEGROUPDESCRIPTORW, fgd) + sizeof(FILEDESCRIPTORW) * files.size();
            auto mem = GlobalAlloc(GHND, bytes);
            if (!mem)
                return E_OUTOFMEMORY;
            auto desc = (FILEGROUPDESCRIPTORW *)GlobalLock(mem);
            if (!desc)
            {
                GlobalFree(mem);
                return E_OUTOFMEMORY;
            }
            desc->cItems = (UINT)files.size();
            for (size_t i = 0; i < files.size(); ++i)
            {
                auto &d = desc->fgd[i];
                auto &item = files[i];
                d.dwFlags = FD_ATTRIBUTES | FD_PROGRESSUI | FD_UNICODE;
                d.dwFileAttributes = item.entry.folder ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
                if (!item.entry.folder)
                {
                    d.dwFlags |= FD_FILESIZE;
                    d.nFileSizeHigh = (DWORD)(item.entry.size >> 32);
                    d.nFileSizeLow = (DWORD)item.entry.size;
                }
                wcscpy_s(d.cFileName, item.relative.c_str());
            }
            GlobalUnlock(mem);
            out->tymed = TYMED_HGLOBAL;
            out->hGlobal = mem;
            return S_OK;
        }
        if (f->cfFormat == contents)
        {
            if (f->lindex < 0 || size_t(f->lindex) >= files.size() || files[f->lindex].entry.folder)
                return DV_E_LINDEX;
            hr = CreateEntryStream(core, archive, files[f->lindex].entry, password, &out->pstm);
            if (SUCCEEDED(hr))
                out->tymed = TYMED_ISTREAM;
            return hr;
        }
        return extra->GetData(f, out);
    }
    HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD direction, IEnumFORMATETC **out) override
    {
        if (direction != DATADIR_GET)
            return E_NOTIMPL;
        FORMATETC formats[] = {{group, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL},
                               {contents, nullptr, DVASPECT_CONTENT, -1, TYMED_ISTREAM}};
        return SHCreateStdEnumFmtEtc(2, formats, out);
    }
    HRESULT STDMETHODCALLTYPE SetData(FORMATETC *f, STGMEDIUM *m, BOOL release) override
    {
        return extra->SetData(f, m, release);
    }
    HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC *, STGMEDIUM *) override
    {
        return DATA_E_FORMATETC;
    }
    HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC *, FORMATETC *out) override
    {
        if (out)
            out->ptd = nullptr;
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC *, DWORD, IAdviseSink *, DWORD *) override
    {
        return OLE_E_ADVISENOTSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override
    {
        return OLE_E_ADVISENOTSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA **) override
    {
        return OLE_E_ADVISENOTSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE SetAsyncMode(BOOL a) override
    {
        async = a;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetAsyncMode(BOOL *value) override
    {
        if (!value)
            return E_POINTER;
        *value = async;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE StartOperation(IBindCtx *) override
    {
        if (!active.exchange(true))
            AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE InOperation(BOOL *value) override
    {
        if (!value)
            return E_POINTER;
        *value = active;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE EndOperation(HRESULT, IBindCtx *, DWORD) override
    {
        if (active.exchange(false))
            Release();
        return S_OK;
    }
};

HRESULT CreateArchiveExport(const Options &o, const Session &s, const std::vector<Entry> &entries,
                            const std::wstring &folder, const std::vector<std::wstring> &selected, IDataObject **result)
{
    std::map<std::wstring, Entry> tree;
    for (auto &e : entries)
    {
        auto norm = e.name;
        std::replace(norm.begin(), norm.end(), L'\\', L'/');
        while (!norm.empty() && norm.back() == L'/')
            norm.pop_back();
        if (!norm.starts_with(folder))
            continue;
        bool include = false;
        for (auto &name : selected)
            if (norm == name || norm.starts_with(name + L"/"))
            {
                include = true;
                break;
            }
        if (!include)
            continue;
        auto rel = fs::path(MemberPath(norm.substr(folder.size()))).make_preferred().wstring();
        if (rel.size() >= MAX_PATH)
            throw std::runtime_error(Utf8(o.text(L"Invalid")));
        auto [it, newItem] = tree.emplace(rel, e);
        if (!newItem && !(e.folder && it->second.folder))
            throw std::runtime_error(Utf8(o.text(L"Invalid")));
        for (auto p = fs::path(rel).parent_path(); !p.empty(); p = p.parent_path())
        {
            auto [parent, fresh] = tree.emplace(p.wstring(), Entry{p.wstring(), 0, true, false});
            if (!parent->second.folder)
                throw std::runtime_error(Utf8(o.text(L"Invalid")));
        }
    }
    if (tree.empty())
        return E_INVALIDARG;
    std::vector<TransferEntry> files;
    for (auto &[name, entry] : tree)
        files.push_back({name, entry});
    auto value = Make<ArchiveExport>(o, s, std::move(files));
    if (!value)
        return E_OUTOFMEMORY;
    auto hr = value->Initialize();
    return FAILED(hr) ? hr : value.CopyTo(result);
}
