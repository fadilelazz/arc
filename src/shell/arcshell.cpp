// arcshell.dll: the classic Explorer context menu. It only builds menu items and starts ARC.exe
// (found next to this DLL). No archive code runs inside Explorer.
#include "../common/shellnames.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <memory>
#include <new>

namespace fs = std::filesystem;

namespace {

HINSTANCE g_module = nullptr;
LONG g_objects = 0;

struct Command {
    std::wstring label;
    const wchar_t* arguments;
    unsigned item; // arc::MenuItem
};

DWORD menuSetting(const wchar_t* name, DWORD fallback) {
    DWORD v = 0, size = sizeof v;
    return RegGetValueW(HKEY_CURRENT_USER, arc::kMenuSettingsKey, name, RRF_RT_REG_DWORD, nullptr, &v, &size) ==
                   ERROR_SUCCESS ? v : fallback;
}

fs::path modulePath() {
    std::wstring s(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(g_module, s.data(), static_cast<DWORD>(s.size()));
        if (!n) return {};
        if (n < s.size()) {
            s.resize(n);
            return s;
        }
        s.resize(s.size() * 2);
    }
}

// '&' marks an accelerator in menus.
std::wstring menuText(const std::wstring& s) {
    std::wstring out;
    for (wchar_t c : s) {
        out += c;
        if (c == L'&') out += c;
    }
    return out;
}

std::wstring shortened(const std::wstring& s) {
    return s.size() <= 40 ? s : s.substr(0, 37) + L"...";
}

HBITMAP menuIcon() {
    const int size = GetSystemMetrics(SM_CXSMICON);
    HICON icon = static_cast<HICON>(LoadImageW(g_module, MAKEINTRESOURCEW(1), IMAGE_ICON, size, size, 0));
    if (!icon) return nullptr;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = size;
    bi.bmiHeader.biHeight = -size;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp) {
        HGDIOBJ old = SelectObject(dc, bmp);
        DrawIconEx(dc, 0, 0, icon, size, size, 0, nullptr, DI_NORMAL);
        SelectObject(dc, old);
    }
    DeleteDC(dc);
    DestroyIcon(icon);
    return bmp;
}

// The selection is passed in a file: it can be far longer than a command line allows.
fs::path writeList(const std::vector<fs::path>& files) {
    wchar_t temp[MAX_PATH + 1] = L"";
    if (!GetTempPathW(MAX_PATH + 1, temp)) return {};
    std::wstring text;
    for (auto& f : files) text += f.wstring() + L"\n";
    for (int attempt = 0; attempt < 100; ++attempt) {
        const fs::path out = fs::path(temp) / (L"arc-list-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                                               std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(attempt) +
                                               L".tmp");
        HANDLE h = CreateFileW(out.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        const DWORD size = static_cast<DWORD>(text.size() * sizeof(wchar_t));
        DWORD written = 0;
        const bool ok = WriteFile(h, text.data(), size, &written, nullptr) && written == size;
        CloseHandle(h);
        if (ok) return out;
        DeleteFileW(out.c_str());
        break;
    }
    return {};
}

class Menu final : public IShellExtInit, public IContextMenu {
public:
    Menu() { InterlockedIncrement(&g_objects); }
    ~Menu() {
        if (bitmap_) DeleteObject(bitmap_);
        InterlockedDecrement(&g_objects);
    }

    STDMETHODIMP QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        if (iid == IID_IUnknown || iid == IID_IShellExtInit) *out = static_cast<IShellExtInit*>(this);
        else if (iid == IID_IContextMenu) *out = static_cast<IContextMenu*>(this);
        else {
            *out = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&refs_); }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG n = InterlockedDecrement(&refs_);
        if (!n) delete this;
        return n;
    }

    STDMETHODIMP Initialize(PCIDLIST_ABSOLUTE, IDataObject* data, HKEY) override {
        try {
            files_.clear();
            if (!data) return E_INVALIDARG;
            FORMATETC format{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
            STGMEDIUM medium{};
            if (FAILED(data->GetData(&format, &medium))) return E_FAIL;
            const HDROP drop = static_cast<HDROP>(medium.hGlobal);
            const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
            for (UINT i = 0; i < count; ++i) {
                std::wstring s(DragQueryFileW(drop, i, nullptr, 0) + 1, L'\0');
                s.resize(DragQueryFileW(drop, i, s.data(), static_cast<UINT>(s.size())));
                if (!s.empty()) files_.emplace_back(s);
            }
            ReleaseStgMedium(&medium);
            return files_.empty() ? E_FAIL : S_OK;
        } catch (...) { return E_FAIL; }
    }

    STDMETHODIMP QueryContextMenu(HMENU menu, UINT position, UINT first, UINT last, UINT flags) override {
        try {
            if ((flags & CMF_DEFAULTONLY) || files_.empty()) return MAKE_HRESULT(SEVERITY_SUCCESS, 0, 0);
            build();
            const HRESULT added = MAKE_HRESULT(SEVERITY_SUCCESS, 0, static_cast<USHORT>(commands_.size()));
            if (commands_.empty() || first + commands_.size() > last + 1ull)
                return MAKE_HRESULT(SEVERITY_SUCCESS, 0, 0);

            const bool grouped = menuSetting(L"Submenu", 1) != 0;
            if (menuSetting(L"Icon", 1) != 0) {
                if (!bitmap_) bitmap_ = menuIcon();
            } else if (bitmap_) {
                DeleteObject(bitmap_);
                bitmap_ = nullptr;
            }
            HMENU target = grouped ? CreatePopupMenu() : menu;
            if (!target) return E_OUTOFMEMORY;
            UINT at = grouped ? 0 : position;
            for (size_t i = 0; i < commands_.size(); ++i) {
                // A line between the extract and the compress actions.
                if (i && commands_[i].item >= arc::kMenuCompress7z && commands_[i - 1].item < arc::kMenuCompress7z)
                    InsertMenuW(target, at++, MF_BYPOSITION | MF_SEPARATOR, 0, nullptr);
                MENUITEMINFOW entry{sizeof entry};
                entry.fMask = MIIM_ID | MIIM_STRING;
                entry.wID = first + static_cast<UINT>(i);
                entry.dwTypeData = commands_[i].label.data();
                if (!grouped && bitmap_) {
                    entry.fMask |= MIIM_BITMAP;
                    entry.hbmpItem = bitmap_;
                }
                InsertMenuItemW(target, at++, TRUE, &entry);
            }
            if (!grouped) return added;

            MENUITEMINFOW item{sizeof item};
            item.fMask = MIIM_SUBMENU | MIIM_STRING;
            item.hSubMenu = target;
            item.dwTypeData = const_cast<wchar_t*>(L"ARC");
            if (bitmap_) {
                item.fMask |= MIIM_BITMAP;
                item.hbmpItem = bitmap_;
            }
            if (!InsertMenuItemW(menu, position, TRUE, &item)) {
                DestroyMenu(target);
                return E_FAIL;
            }
            return added;
        } catch (...) { return E_FAIL; }
    }

    STDMETHODIMP InvokeCommand(CMINVOKECOMMANDINFO* info) override {
        try {
            if (!info || HIWORD(info->lpVerb)) return E_FAIL; // named verbs are not offered
            const size_t i = LOWORD(info->lpVerb);
            if (i >= commands_.size()) return E_FAIL;
            const fs::path app = modulePath().parent_path() / L"ARC.exe";
            const fs::path list = writeList(files_);
            if (list.empty()) return E_FAIL;
            std::wstring line = L"\"" + app.wstring() + L"\" " + commands_[i].arguments + L" --list \"" +
                                list.wstring() + L"\"";
            STARTUPINFOW si{sizeof si};
            PROCESS_INFORMATION pi{};
            if (!CreateProcessW(app.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
                DeleteFileW(list.c_str());
                MessageBoxW(info->hwnd, L"ARC.exe could not be started. Reinstall ARC.", L"ARC", MB_ICONERROR);
                return E_FAIL;
            }
            AllowSetForegroundWindow(pi.dwProcessId);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return S_OK;
        } catch (...) { return E_FAIL; }
    }

    STDMETHODIMP GetCommandString(UINT_PTR, UINT, UINT*, CHAR*, UINT) override { return E_NOTIMPL; }

private:
    void build() {
        commands_.clear();
        std::error_code ec;
        const bool archives = std::all_of(files_.begin(), files_.end(), [&](const fs::path& p) {
            return arc::hasArchiveName(p) && !fs::is_directory(p, ec);
        });
        if (archives) {
            commands_.push_back({L"Extract Here", L"--extract-here", arc::kMenuExtractHere});
            const std::wstring target = files_.size() == 1
                                            ? L"Extract to " + menuText(shortened(arc::archiveStem(files_[0]))) + L"\\"
                                            : std::wstring(L"Extract each to its own folder");
            commands_.push_back({target, L"--extract-named", arc::kMenuExtractNamed});
            commands_.push_back({L"Extract files...", L"--extract-to", arc::kMenuExtractTo});
            commands_.push_back({L"Test archive", L"--test", arc::kMenuTest});
        }
        const std::wstring base =
            menuText(shortened(arc::newArchiveBase(files_, fs::is_directory(files_[0], ec))));
        commands_.push_back({L"Compress to " + base + L".7z", L"--compress 7z", arc::kMenuCompress7z});
        commands_.push_back({L"Compress to " + base + L".zip", L"--compress zip", arc::kMenuCompressZip});
        commands_.push_back({L"Add to archive...", L"--add", arc::kMenuAdd});

        const DWORD enabled = menuSetting(L"Items", arc::kMenuAllItems);
        commands_.erase(std::remove_if(commands_.begin(), commands_.end(),
                                       [&](const Command& c) { return !(enabled & c.item); }),
                        commands_.end());
    }

    LONG refs_ = 1;
    std::vector<fs::path> files_;
    std::vector<Command> commands_;
    HBITMAP bitmap_ = nullptr;
};

class Factory final : public IClassFactory {
public:
    // A single static object: reference counts do not control its lifetime.
    STDMETHODIMP QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        if (iid == IID_IUnknown || iid == IID_IClassFactory) {
            *out = static_cast<IClassFactory*>(this);
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 2; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        auto* menu = new (std::nothrow) Menu;
        if (!menu) return E_OUTOFMEMORY;
        const HRESULT hr = menu->QueryInterface(iid, out);
        menu->Release();
        return hr;
    }
    STDMETHODIMP LockServer(BOOL lock) override {
        if (lock) InterlockedIncrement(&g_objects);
        else InterlockedDecrement(&g_objects);
        return S_OK;
    }
};

Factory g_factory;
} // namespace

extern "C" BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        DisableThreadLibraryCalls(module);
    }
    return TRUE;
}

extern "C" HRESULT WINAPI DllGetClassObject(REFCLSID clsid, REFIID iid, void** out) {
    if (!out) return E_POINTER;
    *out = nullptr;
    CLSID ours{};
    if (FAILED(CLSIDFromString(arc::kShellClsid, &ours)) || clsid != ours) return CLASS_E_CLASSNOTAVAILABLE;
    return g_factory.QueryInterface(iid, out);
}

extern "C" HRESULT WINAPI DllCanUnloadNow() { return g_objects ? S_FALSE : S_OK; }
