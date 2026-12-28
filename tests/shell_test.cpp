// Loads arcshell.dll the way Explorer does, checks the menu it builds and runs two of its commands
// end to end. The DLL must sit next to ARC.exe and 7z.dll.
//   shell_test <arcshell.dll> <empty work folder>
#include "../src/common/shellnames.h"

#include <windows.h>
#include <shlobj.h>
#include <cstdio>
#include <map>

namespace fs = std::filesystem;

static int failures = 0;
static void check(const char* name, bool ok) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) ++failures;
}

struct Built {
    IContextMenu* menu = nullptr;
    std::map<std::wstring, UINT> items; // label -> command offset
};

static Built build(IClassFactory* factory, const std::vector<fs::path>& files) {
    constexpr UINT kFirst = 100;
    Built out;
    std::vector<PIDLIST_ABSOLUTE> ids;
    for (auto& f : files) {
        PIDLIST_ABSOLUTE id = nullptr;
        if (SUCCEEDED(SHParseDisplayName(f.c_str(), nullptr, &id, 0, nullptr))) ids.push_back(id);
    }
    IShellItemArray* array = nullptr;
    IDataObject* data = nullptr;
    if (ids.size() == files.size() &&
        SUCCEEDED(SHCreateShellItemArrayFromIDLists(static_cast<UINT>(ids.size()),
                                                    const_cast<PCIDLIST_ABSOLUTE*>(ids.data()), &array)))
        array->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&data));
    IShellExtInit* init = nullptr;
    if (data && SUCCEEDED(factory->CreateInstance(nullptr, IID_PPV_ARGS(&init))) &&
        SUCCEEDED(init->Initialize(nullptr, data, nullptr)) && SUCCEEDED(init->QueryInterface(IID_PPV_ARGS(&out.menu)))) {
        HMENU menu = CreatePopupMenu();
        out.menu->QueryContextMenu(menu, 0, kFirst, 0x7FFF, CMF_NORMAL);
        HMENU sub = GetSubMenu(menu, 0);
        for (int i = 0; sub && i < GetMenuItemCount(sub); ++i) {
            wchar_t text[300] = L"";
            if (GetMenuStringW(sub, i, text, 300, MF_BYPOSITION))
                out.items[text] = GetMenuItemID(sub, i) - kFirst;
        }
        DestroyMenu(menu);
    }
    if (init) init->Release();
    if (data) data->Release();
    if (array) array->Release();
    for (auto id : ids) CoTaskMemFree(id);
    for (auto& [label, offset] : out.items) std::printf("     menu: %ls\n", label.c_str());
    return out;
}

static bool invoke(const Built& b, const std::wstring& label, const fs::path& expected) {
    const auto it = b.items.find(label);
    if (it == b.items.end()) return false;
    CMINVOKECOMMANDINFO info{sizeof info};
    info.lpVerb = MAKEINTRESOURCEA(it->second);
    info.nShow = SW_SHOWNORMAL;
    if (FAILED(b.menu->InvokeCommand(&info))) return false;
    std::error_code ec;
    for (int i = 0; i < 300 && !fs::exists(expected, ec); ++i) Sleep(100);
    return fs::exists(expected, ec);
}

int wmain(int argc, wchar_t** argv) {
    if (argc != 3) return 2;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 2;
    const HMODULE dll = LoadLibraryW(fs::absolute(argv[1]).c_str());
    using GetClassObject = HRESULT(WINAPI*)(REFCLSID, REFIID, void**);
    const auto get = dll ? reinterpret_cast<GetClassObject>(reinterpret_cast<void*>(GetProcAddress(dll, "DllGetClassObject")))
                         : nullptr;
    CLSID clsid{};
    IClassFactory* factory = nullptr;
    if (get && SUCCEEDED(CLSIDFromString(arc::kShellClsid, &clsid))) get(clsid, IID_PPV_ARGS(&factory));
    check("DLL loads and creates its class factory", factory != nullptr);
    if (!factory) return 1;

    const fs::path work = fs::absolute(argv[2]) / L"menu & test";
    fs::create_directories(work);
    for (const wchar_t* name : {L"a.txt", L"b.txt"}) {
        if (FILE* f = _wfopen((work / name).c_str(), L"wb")) {
            std::fputs("hello from the shell test\n", f);
            std::fclose(f);
        }
    }

    Built file = build(factory, {work / L"a.txt"});
    check("a plain file offers compression only",
          file.items.count(L"Compress to a.7z") && file.items.count(L"Compress to a.zip") &&
              file.items.count(L"Add to archive...") && !file.items.count(L"Extract Here"));
    check("Compress to .zip creates the archive", invoke(file, L"Compress to a.zip", work / L"a.zip"));

    Built zip = build(factory, {work / L"a.zip"});
    check("an archive offers extraction",
          zip.items.count(L"Extract Here") && zip.items.count(L"Extract to a\\") &&
              zip.items.count(L"Extract files...") && zip.items.count(L"Test archive"));
    check("Extract to <name>\\ extracts", invoke(zip, L"Extract to a\\", work / L"a" / L"a.txt"));

    Built two = build(factory, {work / L"a.txt", work / L"b.txt"});
    check("'&' is escaped in folder names", two.items.count(L"Compress to menu && test.7z") == 1);

    // The setup's menu options, on the current user's registry; removed again straight away.
    auto option = [](const wchar_t* name, DWORD v) {
        RegSetKeyValueW(HKEY_CURRENT_USER, arc::kMenuSettingsKey, name, REG_DWORD, &v, sizeof v);
    };
    option(L"Items", arc::kMenuAllItems & ~arc::kMenuExtractHere);
    Built fewer = build(factory, {work / L"a.zip"});
    check("a switched-off action is not offered",
          !fewer.items.count(L"Extract Here") && fewer.items.count(L"Test archive"));
    RegDeleteTreeW(HKEY_CURRENT_USER, arc::kMenuSettingsKey);

    for (Built* b : {&file, &zip, &two, &fewer})
        if (b->menu) b->menu->Release();
    factory->Release();
    std::printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
