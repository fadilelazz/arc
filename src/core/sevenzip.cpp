// Library loading, property helpers and streams.
#include "Common/MyInitGuid.h" // must be first: this file defines the interface GUIDs
#include "sevenzip.h"
#include <cstdio>
#include <cstring>

namespace arc::z {

std::wstring validUnicode(std::wstring_view s) {
    std::wstring out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        const uint32_t c = static_cast<uint32_t>(s[i]);
        const uint32_t next = i + 1 < s.size() ? static_cast<uint32_t>(s[i + 1]) : 0;
        if (c >= 0xD800 && c <= 0xDBFF && next >= 0xDC00 && next <= 0xDFFF) {
            if constexpr (sizeof(wchar_t) == 4) {
                out += static_cast<wchar_t>(0x10000 + ((c - 0xD800) << 10) + (next - 0xDC00));
            } else {
                out += s[i];
                out += s[i + 1];
            }
            ++i;
        } else if ((c >= 0xD800 && c <= 0xDFFF) || c > 0x10FFFF) {
            out += static_cast<wchar_t>(0xFFFD);
        } else {
            out += s[i];
        }
    }
    return out;
}

void put(PROPVARIANT* v, const std::wstring& s) {
    v->bstrVal = SysAllocStringLen(s.data(), static_cast<UINT>(s.size()));
    v->vt = v->bstrVal ? VT_BSTR : VT_EMPTY;
}
void put(PROPVARIANT* v, uint64_t n) { v->vt = VT_UI8; v->uhVal.QuadPart = n; }
void put(PROPVARIANT* v, uint32_t n) { v->vt = VT_UI4; v->ulVal = n; }
void put(PROPVARIANT* v, bool b) { v->vt = VT_BOOL; v->boolVal = b ? VARIANT_TRUE : VARIANT_FALSE; }
void putTime(PROPVARIANT* v, uint64_t t) {
    v->vt = VT_FILETIME;
    v->filetime.dwLowDateTime = static_cast<DWORD>(t);
    v->filetime.dwHighDateTime = static_cast<DWORD>(t >> 32);
}

// ---- Library ----------------------------------------------------------------
namespace {
Func_CreateObject g_create = nullptr;
std::vector<FormatInfo> g_formats;
}

const std::vector<FormatInfo>& formats() { return g_formats; }

HRESULT createObject(const GUID& clsid, const GUID& iid, void** out) {
    if (!g_create) throw Error(Status::Failed, "engine not initialised");
    return g_create(&clsid, &iid, out);
}

GUID formatId(const wchar_t* name) {
    for (auto& f : g_formats)
        if (f.name == name) return f.clsid;
    throw Error(Status::Unsupported, "this 7-Zip library lacks a required format");
}

std::string hresultText(HRESULT hr) {
    if (hr == E_OUTOFMEMORY) return "not enough memory";
    char b[32];
    std::snprintf(b, sizeof b, "error 0x%08X", static_cast<unsigned>(hr));
    return b;
}

// ---- Input stream -----------------------------------------------------------
namespace {
Z7_CLASS_IMP_IInStream(InStream)
public:
    struct Part { fs::path path; uint64_t start, size; };
    std::vector<Part> parts;
    const Control* control = nullptr;
    uint64_t total = 0, pos = 0;
private:
    File file_;
    size_t current_ = SIZE_MAX;
};

Z7_COM7F_IMF(InStream::Read(void* data, UInt32 size, UInt32* processed)) {
    if (processed) *processed = 0;
    if (control && !control->checkpoint()) return E_ABORT;
    if (size == 0 || pos >= total) return S_OK;
    size_t i = 0;
    while (i + 1 < parts.size() && pos >= parts[i + 1].start) ++i;
    if (i != current_) {
        if (!file_.openRead(parts[i].path)) return E_FAIL;
        current_ = i;
    }
    uint64_t local = pos - parts[i].start;
    if (!file_.seek(static_cast<int64_t>(local), SEEK_SET)) return E_FAIL;
    uint64_t left = parts[i].size - local;
    uint32_t want = static_cast<uint32_t>(left < size ? left : size), got = 0;
    if (!file_.read(data, want, got)) return E_FAIL;
    pos += got;
    if (processed) *processed = got;
    return S_OK;
}

Z7_COM7F_IMF(InStream::Seek(Int64 offset, UInt32 origin, UInt64* newPosition)) {
    int64_t base = origin == SEEK_SET ? 0 : origin == SEEK_CUR ? int64_t(pos) : int64_t(total);
    if (origin > SEEK_END || base + offset < 0) return HRESULT_WIN32_ERROR_NEGATIVE_SEEK;
    pos = static_cast<uint64_t>(base + offset);
    if (newPosition) *newPosition = pos;
    return S_OK;
}
}

CMyComPtr<IInStream> openInStream(const std::vector<fs::path>& paths, const Control* control) {
    auto* s = new InStream;
    CMyComPtr<IInStream> ref = s;
    s->control = control;
    for (auto& p : paths) {
        File f;
        if (!f.openRead(p)) throw Error(Status::Failed, "cannot open " + utf8(p));
        uint64_t n = f.size();
        s->parts.push_back({p, s->total, n});
        s->total += n;
    }
    return ref;
}

// ---- Output stream ----------------------------------------------------------
class OutStream final : public IOutStream, public CMyUnknownImp {
    Z7_IFACES_IMP_UNK_2(ISequentialOutStream, IOutStream)
public:
    fs::path base;
    uint64_t volume = 0;
    const Control* control = nullptr;
    std::vector<fs::path> files;
    bool failed = false;

    fs::path partPath(size_t i) const {
        if (!volume) return base;
        char suffix[16];
        std::snprintf(suffix, sizeof suffix, ".%03u", static_cast<unsigned>(i + 1));
        fs::path p = base;
        p += suffix;
        return p;
    }
    // Makes volume i current, creating any volumes up to it.
    bool select(size_t i) {
        if (i == current_) return true;
        if (!file_.close()) return false;
        current_ = SIZE_MAX;
        while (files.size() <= i) {
            File f;
            fs::path p = partPath(files.size());
            if (!f.create(p)) return false;
            files.push_back(p);
        }
        // Reopen without truncating.
        if (!openExisting(files[i])) return false;
        current_ = i;
        return true;
    }
    bool close() {
        current_ = SIZE_MAX;
        return file_.close();
    }

private:
    bool openExisting(const fs::path& p);
    File file_;
    size_t current_ = SIZE_MAX;
    uint64_t pos_ = 0, size_ = 0;
};

bool OutStream::openExisting(const fs::path& p) { return file_.openUpdate(p); }

Z7_COM7F_IMF(OutStream::Write(const void* data, UInt32 size, UInt32* processed)) {
    if (processed) *processed = 0;
    if (control && !control->checkpoint()) return E_ABORT;
    if (size == 0) return S_OK;
    size_t i = volume ? static_cast<size_t>(pos_ / volume) : 0;
    if (volume && i >= 9999) { failed = true; return E_FAIL; }
    uint64_t local = volume ? pos_ % volume : pos_;
    uint32_t n = size;
    if (volume && volume - local < n) n = static_cast<uint32_t>(volume - local);
    if (!select(i) || !file_.seek(static_cast<int64_t>(local), SEEK_SET) || !file_.write(data, n)) {
        failed = true;
        return E_FAIL;
    }
    pos_ += n;
    if (pos_ > size_) size_ = pos_;
    if (processed) *processed = n;
    return S_OK;
}

Z7_COM7F_IMF(OutStream::Seek(Int64 offset, UInt32 origin, UInt64* newPosition)) {
    int64_t from = origin == SEEK_SET ? 0 : origin == SEEK_CUR ? int64_t(pos_) : int64_t(size_);
    if (origin > SEEK_END || from + offset < 0) return HRESULT_WIN32_ERROR_NEGATIVE_SEEK;
    pos_ = static_cast<uint64_t>(from + offset);
    if (newPosition) *newPosition = pos_;
    return S_OK;
}

Z7_COM7F_IMF(OutStream::SetSize(UInt64 newSize)) {
    size_t count = volume ? static_cast<size_t>((newSize + volume - 1) / volume) : 1;
    if (count == 0) count = 1;
    while (files.size() > count) {
        if (!close()) return E_FAIL;
        std::error_code ec;
        fs::remove(files.back(), ec);
        files.pop_back();
    }
    if (!select(count - 1)) return E_FAIL;
    if (!file_.truncate(volume ? newSize - (count - 1) * volume : newSize)) return E_FAIL;
    size_ = newSize;
    return S_OK;
}

OutHandle createOutStream(const fs::path& base, uint64_t volumeSize, const Control* control) {
    OutHandle h;
    h.impl = new OutStream;
    h.stream = h.impl;
    h.impl->base = base;
    h.impl->volume = volumeSize;
    h.impl->control = control;
    if (!h.impl->select(0)) throw Error(Status::Failed, "cannot create " + utf8(base));
    return h;
}
bool OutHandle::finish() { return impl->close() && !impl->failed; }
std::vector<fs::path> OutHandle::files() const { return impl->files; }
}

// ---- Engine initialisation --------------------------------------------------
namespace arc {
void initEngine(const fs::path& library) {
#ifdef _WIN32
    const char* name = "7z.dll";
#else
    const char* name = "7z.so";
#endif
    fs::path p = library.empty() ? executableDir() / name : library;
    void* lib = loadLibrary(p);
    if (!lib) throw Error(Status::Failed, "cannot load " + utf8(p));
    z::g_create = reinterpret_cast<Func_CreateObject>(findSymbol(lib, "CreateObject"));
    auto count = reinterpret_cast<Func_GetNumberOfFormats>(findSymbol(lib, "GetNumberOfFormats"));
    auto prop = reinterpret_cast<Func_GetHandlerProperty2>(findSymbol(lib, "GetHandlerProperty2"));
    if (!z::g_create || !count || !prop) throw Error(Status::Failed, "not a 7-Zip library: " + utf8(p));
    UInt32 n = 0;
    count(&n);
    z::g_formats.clear();
    for (UInt32 i = 0; i < n; ++i) {
        z::FormatInfo f;
        z::Prop nameProp, ext, id;
        prop(i, NArchive::NHandlerPropID::kName, &nameProp);
        prop(i, NArchive::NHandlerPropID::kExtension, &ext);
        prop(i, NArchive::NHandlerPropID::kClassID, &id);
        // The class id is a BSTR holding the 16 raw bytes of a GUID.
        if (id.vt != VT_BSTR || SysStringByteLen(id.bstrVal) != sizeof(GUID)) continue;
        std::memcpy(&f.clsid, id.bstrVal, sizeof(GUID));
        f.name = nameProp.str();
        f.extensions = ext.str();
        z::g_formats.push_back(f);
    }
}
}
