// The standard Windows file and folder pickers (they follow the app's dark mode on their own).
#include "dialogs.h"
#include <shobjidl.h>

namespace arc::ui {
namespace {
template <class T>
struct Com {
    T* p = nullptr;
    ~Com() { if (p) p->Release(); }
    T* operator->() const { return p; }
};

std::optional<fs::path> itemPath(IShellItem* item) {
    PWSTR s = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &s))) return std::nullopt;
    fs::path p(s);
    CoTaskMemFree(s);
    return p;
}
} // namespace

std::vector<fs::path> pickFiles(HWND owner, const wchar_t* title, bool multiple) {
    std::vector<fs::path> out;
    Com<IFileOpenDialog> d;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d.p)))) return out;
    DWORD opts = 0;
    d->GetOptions(&opts);
    d->SetOptions(opts | FOS_FORCEFILESYSTEM | (multiple ? FOS_ALLOWMULTISELECT : 0));
    d->SetTitle(title);
    if (FAILED(d->Show(owner))) return out;
    Com<IShellItemArray> items;
    if (FAILED(d->GetResults(&items.p))) return out;
    DWORD n = 0;
    items->GetCount(&n);
    for (DWORD i = 0; i < n; ++i) {
        Com<IShellItem> it;
        if (SUCCEEDED(items->GetItemAt(i, &it.p)))
            if (auto p = itemPath(it.p)) out.push_back(*p);
    }
    return out;
}

std::optional<fs::path> pickFolder(HWND owner, const wchar_t* title) {
    Com<IFileOpenDialog> d;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d.p))))
        return std::nullopt;
    DWORD opts = 0;
    d->GetOptions(&opts);
    d->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_PICKFOLDERS);
    d->SetTitle(title);
    Com<IShellItem> it;
    if (FAILED(d->Show(owner)) || FAILED(d->GetResult(&it.p))) return std::nullopt;
    return itemPath(it.p);
}

std::optional<fs::path> pickSaveFile(HWND owner, const std::wstring& suggested, bool confirmReplace) {
    Com<IFileSaveDialog> d;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d.p))))
        return std::nullopt;
    const COMDLG_FILTERSPEC types[] = {{L"All files", L"*.*"}};
    d->SetFileTypes(ARRAYSIZE(types), types);
    d->SetFileName(suggested.c_str());
    d->SetTitle(L"Save as");
    DWORD opts = 0;
    d->GetOptions(&opts);
    opts |= FOS_FORCEFILESYSTEM;
    // New archives are never overwritten by the engine, so asking there would be misleading.
    d->SetOptions(confirmReplace ? opts | FOS_OVERWRITEPROMPT : opts & ~FOS_OVERWRITEPROMPT);
    Com<IShellItem> it;
    if (FAILED(d->Show(owner)) || FAILED(d->GetResult(&it.p))) return std::nullopt;
    return itemPath(it.p);
}
}
