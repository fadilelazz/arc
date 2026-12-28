// Internal: everything that touches the 7-Zip SDK headers.
#pragma once
#include "arc.h"
#include <map>

#include "Common/MyWindows.h"
#include "Common/MyCom.h"
#include "7zip/Archive/IArchive.h"
#include "7zip/ICoder.h"
#include "7zip/IPassword.h"

namespace arc::z {

// Names come from untrusted archives: replace unpaired surrogates, which cannot be converted to UTF-8.
// Where wchar_t is 32-bit (test builds) surrogate pairs are also merged.
std::wstring validUnicode(std::wstring_view s);

// ---- PROPVARIANT / BSTR helpers --------------------------------------------
struct Prop : PROPVARIANT {
    Prop() { vt = VT_EMPTY; wReserved1 = 0; uhVal.QuadPart = 0; }
    ~Prop() { clear(); }
    Prop(const Prop&) = delete;
    Prop& operator=(const Prop&) = delete;
    void clear() {
        if (vt == VT_BSTR) SysFreeString(bstrVal);
        vt = VT_EMPTY;
    }
    std::wstring str() const {
        return vt == VT_BSTR && bstrVal ? validUnicode({bstrVal, SysStringLen(bstrVal)}) : std::wstring();
    }
    uint64_t num() const {
        if (vt == VT_UI8) return uhVal.QuadPart;
        if (vt == VT_UI4) return ulVal;
        if (vt == VT_I8) return static_cast<uint64_t>(hVal.QuadPart);
        return 0;
    }
    bool flag() const { return vt == VT_BOOL && boolVal != VARIANT_FALSE; }
    uint64_t ticks() const {
        return vt == VT_FILETIME ? (uint64_t(filetime.dwHighDateTime) << 32) | filetime.dwLowDateTime : 0;
    }
};

// Used to fill a PROPVARIANT that 7-Zip will own and clear.
void put(PROPVARIANT* v, const std::wstring& s);
void put(PROPVARIANT* v, uint64_t n);
void put(PROPVARIANT* v, uint32_t n);
void put(PROPVARIANT* v, bool b);
void putTime(PROPVARIANT* v, uint64_t ticks);

// ---- Library ----------------------------------------------------------------
struct FormatInfo {
    std::wstring name, extensions;
    GUID clsid{};
};
const std::vector<FormatInfo>& formats();
HRESULT createObject(const GUID& clsid, const GUID& iid, void** out);
GUID formatId(const wchar_t* name);

// ---- Streams ----------------------------------------------------------------
// Read side. Several paths are presented as one continuous stream (.001, .002 ...).
CMyComPtr<IInStream> openInStream(const std::vector<fs::path>& parts, const Control* control);
// Write side. volumeSize > 0 splits into base.001, base.002 ...
class OutStream;
struct OutHandle {
    CMyComPtr<IOutStream> stream;
    OutStream* impl = nullptr;
    bool finish();                       // flush and close; false if any write failed
    std::vector<fs::path> files() const; // files created so far
};
OutHandle createOutStream(const fs::path& base, uint64_t volumeSize, const Control* control);

std::string hresultText(HRESULT hr);

// ---- Rewriting an existing archive (writer.cpp) -----------------------------
struct Rewrite {
    IOutArchive* handler = nullptr;     // the open input handler
    std::wstring format;                // "7z", "zip" or "tar"
    const std::vector<Entry>* entries = nullptr;
    std::vector<uint32_t> remove;
    std::vector<fs::path> add;
    std::wstring folder;
    std::wstring password;              // empty = not encrypted
    bool headerEncrypted = false;
    std::map<uint32_t, std::wstring> renames; // entry index -> new path
    IInArchive* source = nullptr;       // needed for renames: old properties are copied from it
};
// Writes the new archive to `target`; `original` is never packed into itself.
Report rewrite(const Rewrite& job, const fs::path& original, const fs::path& target, const Callbacks& cb);
}
