// Naming rules shared by the Explorer menu (arcshell.dll) and ARC.exe, so that a menu label always
// matches what the command then creates. Standard library only.
#pragma once
#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <string>
#include <vector>

namespace arc {

// CLSID of the context menu handler. It changed in 0.5.0 so that Explorer cannot keep using an older
// DLL, which would start the old program name.
inline constexpr const wchar_t* kShellClsid = L"{C4A7F2D9-61B3-4C8A-A0E5-93D2B7F41C68}";
inline constexpr const wchar_t* kOldShellClsid = L"{8B0E5C1A-4B7E-4F43-9C58-2F6B1D0A7E21}";

// The right-click actions that can be switched off one by one, and where that choice is stored.
enum MenuItem : unsigned {
    kMenuExtractHere = 1, kMenuExtractNamed = 2, kMenuExtractTo = 4, kMenuTest = 8,
    kMenuCompress7z = 16, kMenuCompressZip = 32, kMenuAdd = 64, kMenuAllItems = 127
};
inline constexpr const wchar_t* kUpdateSettingsKey = L"Software\\arc\\Update";
inline constexpr const wchar_t* kMenuSettingsKey = L"Software\\arc\\Menu";

inline std::wstring lowerExtension(const std::filesystem::path& p) {
    std::wstring e = p.extension().wstring();
    for (auto& c : e) c = static_cast<wchar_t>(std::towlower(c));
    return e;
}

inline bool hasArchiveName(const std::filesystem::path& p) {
    static const wchar_t* kExt[] = {L".7z",   L".zip", L".rar",  L".tar", L".gz",   L".tgz", L".bz2", L".tbz2",
                                    L".xz",   L".txz", L".zst",  L".tzst", L".iso", L".cab", L".001"};
    const std::wstring e = lowerExtension(p);
    return std::any_of(std::begin(kExt), std::end(kExt), [&](const wchar_t* k) { return e == k; });
}

// "photos.tar.gz" and "photos.7z.001" both give "photos": the folder an archive is extracted into.
inline std::wstring archiveStem(const std::filesystem::path& p) {
    std::filesystem::path name = p.filename().stem();
    if (lowerExtension(p) == L".001") name = name.stem();
    if (lowerExtension(name) == L".tar") name = name.stem();
    return name.wstring();
}

// The base name of a new archive made from the selection.
inline std::wstring newArchiveBase(const std::vector<std::filesystem::path>& inputs, bool firstIsFolder) {
    std::wstring name;
    if (inputs.size() == 1)
        name = (firstIsFolder ? inputs[0].filename() : inputs[0].stem()).wstring();
    else if (!inputs.empty())
        name = inputs[0].parent_path().filename().wstring();
    // A drive root has no usable name ("C:" or "").
    if (name.empty() || name.find(L':') != std::wstring::npos) name = L"archive";
    return name;
}

// folder/base.ext, or "base (2).ext" ... if that exists. Nothing is ever overwritten.
template <class Exists>
std::filesystem::path freeName(const std::filesystem::path& folder, const std::wstring& base,
                               const std::wstring& extension, Exists exists) {
    std::filesystem::path out = folder / (base + extension);
    for (int i = 2; exists(out) && i < 10000; ++i) out = folder / (base + L" (" + std::to_wstring(i) + L")" + extension);
    return out;
}
}
