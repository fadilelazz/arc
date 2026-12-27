#include "dragdrop.h"
#include <shellapi.h>
#include <shlobj.h>

namespace arc::ui {
namespace {

// Reference counting and QueryInterface shared by the three small COM objects.
template <class I>
class Unknown : public I {
public:
    virtual ~Unknown() = default;
    STDMETHODIMP QueryInterface(REFIID iid, void** out) override {
        if (iid == IID_IUnknown || iid == __uuidof(I)) {
            *out = static_cast<I*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&refs_); }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG n = InterlockedDecrement(&refs_);
        if (!n) delete this;
        return n;
    }

private:
    LONG refs_ = 1;
};

FORMATETC dropFormat() { return {CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL}; }

class Data final : public Unknown<IDataObject> {
public:
    explicit Data(std::vector<fs::path> files) : files_(std::move(files)) {}

    STDMETHODIMP GetData(FORMATETC* f, STGMEDIUM* m) override {
        if (QueryGetData(f) != S_OK) return DV_E_FORMATETC;
        std::wstring list;
        for (auto& p : files_) {
            list += p.native();
            list += L'\0';
        }
        list += L'\0';
        const size_t bytes = sizeof(DROPFILES) + list.size() * sizeof(wchar_t);
        HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
        if (!g) return E_OUTOFMEMORY;
        auto* d = static_cast<DROPFILES*>(GlobalLock(g));
        d->pFiles = sizeof(DROPFILES);
        d->fWide = TRUE;
        memcpy(d + 1, list.data(), list.size() * sizeof(wchar_t));
        GlobalUnlock(g);
        *m = {};
        m->tymed = TYMED_HGLOBAL;
        m->hGlobal = g;
        return S_OK;
    }
    STDMETHODIMP QueryGetData(FORMATETC* f) override {
        return f->cfFormat == CF_HDROP && (f->tymed & TYMED_HGLOBAL) && f->dwAspect == DVASPECT_CONTENT
                   ? S_OK : DV_E_FORMATETC;
    }
    STDMETHODIMP EnumFormatEtc(DWORD direction, IEnumFORMATETC** out) override {
        if (direction != DATADIR_GET) return E_NOTIMPL;
        FORMATETC f = dropFormat();
        return SHCreateStdEnumFmtEtc(1, &f, out);
    }
    STDMETHODIMP GetDataHere(FORMATETC*, STGMEDIUM*) override { return E_NOTIMPL; }
    STDMETHODIMP GetCanonicalFormatEtc(FORMATETC*, FORMATETC* out) override { out->ptd = nullptr; return E_NOTIMPL; }
    STDMETHODIMP SetData(FORMATETC*, STGMEDIUM*, BOOL) override { return E_NOTIMPL; }
    STDMETHODIMP DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override { return OLE_E_ADVISENOTSUPPORTED; }
    STDMETHODIMP DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }
    STDMETHODIMP EnumDAdvise(IEnumSTATDATA**) override { return OLE_E_ADVISENOTSUPPORTED; }

private:
    std::vector<fs::path> files_;
};

class Source final : public Unknown<IDropSource> {
public:
    explicit Source(const std::function<bool()>& materialize) : materialize_(materialize) {}
    STDMETHODIMP QueryContinueDrag(BOOL escape, DWORD keys) override {
        if (escape || (keys & MK_RBUTTON)) return DRAGDROP_S_CANCEL;
        if (keys & MK_LBUTTON) return S_OK;
        if (effect_ == DROPEFFECT_NONE) return DRAGDROP_S_CANCEL;
        if (!done_) {
            done_ = true;
            ready_ = materialize_();
        }
        return ready_ ? DRAGDROP_S_DROP : DRAGDROP_S_CANCEL;
    }
    STDMETHODIMP GiveFeedback(DWORD effect) override {
        if (!done_) effect_ = effect;
        return DRAGDROP_S_USEDEFAULTCURSORS;
    }

private:
    const std::function<bool()>& materialize_;
    DWORD effect_ = DROPEFFECT_NONE;
    bool done_ = false, ready_ = false;
};

class Target final : public Unknown<IDropTarget> {
public:
    std::function<bool()> accept;
    std::function<void(std::vector<fs::path>)> dropped;

    STDMETHODIMP DragEnter(IDataObject* data, DWORD, POINTL, DWORD* effect) override {
        FORMATETC f = dropFormat();
        files_ = data->QueryGetData(&f) == S_OK;
        set(effect);
        return S_OK;
    }
    STDMETHODIMP DragOver(DWORD, POINTL, DWORD* effect) override { set(effect); return S_OK; }
    STDMETHODIMP DragLeave() override { return S_OK; }
    STDMETHODIMP Drop(IDataObject* data, DWORD, POINTL, DWORD* effect) override {
        set(effect);
        if (*effect == DROPEFFECT_NONE) return S_OK;
        FORMATETC f = dropFormat();
        STGMEDIUM m{};
        if (FAILED(data->GetData(&f, &m))) return S_OK;
        std::vector<fs::path> paths;
        const HDROP drop = static_cast<HDROP>(m.hGlobal);
        const UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n; ++i) {
            std::wstring s(DragQueryFileW(drop, i, nullptr, 0) + 1, L'\0');
            s.resize(DragQueryFileW(drop, i, s.data(), static_cast<UINT>(s.size())));
            paths.emplace_back(s);
        }
        ReleaseStgMedium(&m);
        if (!paths.empty()) dropped(std::move(paths));
        return S_OK;
    }

private:
    void set(DWORD* effect) const {
        *effect = files_ && accept() && (*effect & DROPEFFECT_COPY) ? DROPEFFECT_COPY : DROPEFFECT_NONE;
    }
    bool files_ = false;
};
} // namespace

bool registerDropTarget(HWND window, std::function<bool()> accept,
                        std::function<void(std::vector<fs::path>)> dropped) {
    auto* t = new Target;
    t->accept = std::move(accept);
    t->dropped = std::move(dropped);
    const bool ok = SUCCEEDED(RegisterDragDrop(window, t));
    t->Release(); // OLE holds its own reference until RevokeDragDrop
    return ok;
}

void dragFilesOut(const std::vector<fs::path>& files, const std::function<bool()>& materialize) {
    auto* data = new Data(files);
    auto* source = new Source(materialize);
    DWORD effect = DROPEFFECT_NONE;
    DoDragDrop(data, source, DROPEFFECT_COPY, &effect);
    source->Release();
    data->Release();
}
}
