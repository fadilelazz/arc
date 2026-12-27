// The Add and Extract dialogs.
#include "dialogs.h"
#include <algorithm>
#include <cwchar>
#include <cwctype>

namespace arc::ui {
namespace {

std::wstring lowered(std::wstring s) {
    for (auto& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

struct Kind {
    const wchar_t* label;
    const wchar_t* ext;
    Format format;
    bool tarFirst;
};
const Kind kKinds[] = {
    {L"7z", L".7z", Format::SevenZip, false},       {L"ZIP", L".zip", Format::Zip, false},
    {L"TAR (no compression)", L".tar", Format::Tar, false},
    {L"TAR + Zstandard", L".tar.zst", Format::Zstd, true}, {L"TAR + XZ", L".tar.xz", Format::XZ, true},
    {L"TAR + gzip", L".tar.gz", Format::GZip, true},
    // one file only:
    {L"Zstandard (single file)", L".zst", Format::Zstd, false}, {L"XZ (single file)", L".xz", Format::XZ, false},
    {L"gzip (single file)", L".gz", Format::GZip, false},
};
constexpr int kMultiKinds = 6, kAllKinds = 9;

std::wstring withExtension(const std::wstring& path, const wchar_t* ext) {
    std::wstring p = path;
    // Longest first, so ".tar.gz" goes before ".gz".
    for (const wchar_t* known : {L".tar.zst", L".tar.xz", L".tar.gz", L".7z", L".zip", L".tar", L".zst", L".xz", L".gz"}) {
        const size_t n = wcslen(known);
        if (p.size() > n && lowered(p.substr(p.size() - n)) == known) {
            p.resize(p.size() - n);
            break;
        }
    }
    return p + ext;
}

// "100 MB", "1.5GB", "700" (MB). Returns 0 for none, nullopt if unreadable.
std::optional<uint64_t> parseVolume(const std::wstring& text) {
    const std::wstring t = lowered(text);
    if (t.empty() || t.rfind(L"no", 0) == 0) return 0;
    wchar_t* end = nullptr;
    const double n = wcstod(t.c_str(), &end);
    if (end == t.c_str() || !(n > 0) || n > 1e9) return std::nullopt;
    while (*end == L' ') ++end;
    const wchar_t unit = *end;
    const double scale = unit == L'k' ? 1024.0 : unit == L'g' ? 1073741824.0 : unit == L'b' ? 1.0 : 1048576.0;
    return static_cast<uint64_t>(n * scale);
}

enum { idPath = 200, idBrowse, idFormat, idLevel, idDict, idThreads, idSplit, idPass, idConfirm, idShow,
       idNames, idDelete, idComment, idHint };
} // namespace

std::optional<AddRequest> showAddDialog(HWND owner, const std::vector<fs::path>& inputs, const fs::path& suggested) {
    std::error_code ec;
    const bool single = inputs.size() == 1 && fs::is_regular_file(inputs[0], ec);
    std::vector<std::wstring> formats;
    for (int i = 0; i < (single ? kAllKinds : kMultiKinds); ++i) formats.push_back(kKinds[i].label);

    std::vector<uint32_t> threads{0};
    for (uint32_t t = 1; t <= (std::min)(cpuCount(), 64u); t *= 2) threads.push_back(t);
    std::vector<std::wstring> threadNames{L"Auto (" + std::to_wstring(cpuCount()) + L" cores)"};
    for (size_t i = 1; i < threads.size(); ++i) threadNames.push_back(std::to_wstring(threads[i]));

    // Only offer dictionaries that fit in the memory that is free right now.
    std::vector<uint64_t> dicts{0};
    std::vector<std::wstring> dictNames{L"Auto"};
    const uint64_t memory = availableMemory();
    for (uint64_t mb : {1, 4, 16, 32, 64, 128, 256})
        if ((mb << 20) * 12 <= memory) {
            dicts.push_back(mb << 20);
            dictNames.push_back(std::to_wstring(mb) + L" MB");
        }

    const std::wstring what = single ? inputs[0].filename().wstring() : number(inputs.size()) + L" item(s)";
    Dialog d(owner, L"Add to archive - " + what, 520, 508);
    d.label(L"Archive", 20, 18, 90);
    d.edit(idPath, suggested.wstring(), 112, 15, 300);
    d.button(idBrowse, L"Browse...", 420, 13, 80);

    d.label(L"Format", 20, 54, 90);
    d.combo(idFormat, formats, 0, 112, 50, 180);
    d.label(L"Level", 310, 54, 50);
    d.combo(idLevel, {L"Store", L"Fastest", L"Fast", L"Normal", L"Maximum", L"Ultra"}, 3, 364, 50, 136);
    d.label(L"Dictionary", 20, 88, 90);
    d.combo(idDict, dictNames, 0, 112, 84, 180);
    d.label(L"Threads", 310, 88, 54);
    d.combo(idThreads, threadNames, 0, 364, 84, 136);
    d.label(L"Split", 20, 122, 90);
    d.combo(idSplit, {L"No splitting", L"10 MB", L"100 MB", L"700 MB", L"4095 MB"}, 0, 112, 118, 180, true);
    d.label(L"or type a size", 300, 122, 200);

    d.label(L"Password", 20, 166, 90);
    d.edit(idPass, L"", 112, 162, 240, 24, ES_PASSWORD | ES_AUTOHSCROLL);
    d.label(L"Confirm", 20, 198, 90);
    d.edit(idConfirm, L"", 112, 194, 240, 24, ES_PASSWORD | ES_AUTOHSCROLL);
    d.check(idShow, L"Show password", 112, 224, 160);
    d.check(idNames, L"Encrypt file names", 280, 224, 200);
    d.check(idDelete, L"Delete the files after archiving (only after the archive passes a test)", 20, 258, 480);

    d.label(L"Comment (ZIP only)", 20, 292, 200);
    d.edit(idComment, L"", 20, 312, 480, 100, ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | WS_VSCROLL);
    d.label(L"", 20, 418, 480, 36, idHint);
    d.button(IDOK, L"Create", 316, 464, 88, true);
    d.button(IDCANCEL, L"Cancel", 412, 464, 88);

    auto kind = [&] { return kKinds[(std::max)(0, d.selected(idFormat))]; };
    auto splitText = [&](bool selectionChanged) {
        const int i = d.selected(idSplit);
        if (!selectionChanged || i < 0) return d.text(idSplit);
        // The edit box is not updated yet while CBN_SELCHANGE is being handled.
        wchar_t b[64] = L"";
        SendMessageW(d.control(idSplit), CB_GETLBTEXT, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(b));
        return std::wstring(b);
    };
    auto update = [&](bool splitSelected = false) {
        const Kind k = kind();
        const bool lzma = (k.format == Format::SevenZip || k.format == Format::XZ);
        const bool encrypt = k.format == Format::SevenZip || k.format == Format::Zip;
        const bool splittable = encrypt || k.format == Format::Tar;
        const bool split = splittable && parseVolume(splitText(splitSelected)).value_or(1) != 0;
        d.enable(idLevel, k.format != Format::Tar);
        d.enable(idDict, lzma);
        d.enable(idThreads, k.format != Format::Tar && k.format != Format::GZip);
        d.enable(idSplit, splittable);
        d.enable(idPass, encrypt);
        d.enable(idConfirm, encrypt);
        d.enable(idShow, encrypt);
        d.enable(idNames, k.format == Format::SevenZip);
        d.enable(idComment, k.format == Format::Zip && !split);
        std::wstring hint;
        if (k.format == Format::Zip) hint = L"ZIP passwords must be plain English letters, digits and symbols.";
        if (!encrypt) hint = L"Only 7z and ZIP can be password protected.";
        d.setText(idHint, hint);
    };
    update();

    std::optional<AddRequest> result;
    d.onCommand = [&](int id, int code) {
        if (id == IDCANCEL) return d.close(IDCANCEL);
        if (id == idBrowse) {
            if (auto p = pickSaveFile(d.window(), fs::path(d.text(idPath)).filename().wstring()))
                d.setText(idPath, withExtension(p->wstring(), kind().ext));
            return;
        }
        if (id == idFormat && code == CBN_SELCHANGE) {
            d.setText(idPath, withExtension(d.text(idPath), kind().ext));
            return update();
        }
        if (id == idSplit && (code == CBN_SELCHANGE || code == CBN_EDITCHANGE)) return update(code == CBN_SELCHANGE);
        if (id == idShow) {
            for (int e : {idPass, idConfirm}) {
                SendMessageW(d.control(e), EM_SETPASSWORDCHAR, d.checked(idShow) ? 0 : 0x2022, 0);
                InvalidateRect(d.control(e), nullptr, TRUE);
            }
            return;
        }
        if (id != IDOK) return;

        auto fail = [&](const std::wstring& why) { showError(d.window(), why); };
        const Kind k = kind();
        AddRequest r;
        r.options.format = k.format;
        r.options.tarFirst = k.tarFirst;
        r.options.level = static_cast<Level>(d.selected(idLevel));
        if (IsWindowEnabled(d.control(idThreads))) r.options.threads = threads[static_cast<size_t>(d.selected(idThreads))];
        if (IsWindowEnabled(d.control(idDict))) r.options.dictionary = dicts[static_cast<size_t>(d.selected(idDict))];

        std::wstring path = d.text(idPath);
        if (path.empty()) return fail(L"Choose a name for the archive.");
        const std::wstring ext = k.ext;
        if (path.size() <= ext.size() || lowered(path.substr(path.size() - ext.size())) != ext)
            path = withExtension(path, k.ext);
        r.out = fs::path(path).is_absolute() ? fs::path(path) : inputs[0].parent_path() / path;

        if (IsWindowEnabled(d.control(idSplit))) {
            const auto v = parseVolume(d.text(idSplit));
            if (!v) return fail(L"The split size was not understood. Examples: 100 MB, 1.5 GB.");
            if (*v && *v < 65536) return fail(L"Volumes must be at least 64 KB.");
            r.options.volumeSize = *v;
        }
        if (IsWindowEnabled(d.control(idPass))) {
            const std::wstring pass = d.text(idPass);
            if (pass != d.text(idConfirm)) return fail(L"The two passwords do not match.");
            if (r.options.format == Format::Zip &&
                (pass.size() > 99 || std::any_of(pass.begin(), pass.end(), [](wchar_t c) { return c < 0x20 || c > 0x7E; })))
                return fail(L"ZIP passwords must be plain ASCII, up to 99 characters. Use 7z for other characters.");
            r.options.password = pass;
            r.options.encryptNames = d.checked(idNames) && k.format == Format::SevenZip;
            if (d.checked(idNames) && k.format == Format::SevenZip && pass.empty())
                return fail(L"Encrypting file names needs a password.");
        }
        if (IsWindowEnabled(d.control(idComment))) r.options.comment = d.text(idComment);

        fs::path first = r.out;
        if (r.options.volumeSize) first += L".001";
        std::error_code error;
        if (fs::exists(first, error)) return fail(L"A file with this name already exists. arc never overwrites archives.");
        r.options.deleteAfter = d.checked(idDelete);
        if (r.options.deleteAfter &&
            !confirm(d.window(), L"Delete the original files afterwards?",
                     L"They are removed permanently (not to the Recycle Bin), and only if the new archive passes a full test."))
            return;
        result = r;
        d.close(IDOK);
    };
    d.run();
    return result;
}

std::optional<ExtractRequest> showExtractDialog(HWND owner, const fs::path& archive, const std::wstring& folderName,
                                                size_t selected) {
    enum { idHere = 300, idNamed, idCustom, idDest, idBrowse, idOverwrite, idSelected, idOpen };
    const fs::path here = archive.parent_path(), named = here / folderName;

    Dialog d(owner, L"Extract - " + archive.filename().wstring(), 520, 270);
    d.radio(idHere, L"Extract here", 20, 16, 480, false, true);
    d.radio(idNamed, L"Extract to " + folderName + L"\\", 20, 42, 480, true);
    d.radio(idCustom, L"Extract to...", 20, 68, 480, false);
    HWND destination = d.edit(idDest, named.wstring(), 20, 98, 392);
    SetWindowLongW(destination, GWL_STYLE, GetWindowLongW(destination, GWL_STYLE) | WS_GROUP); // ends the radio group
    d.button(idBrowse, L"Browse...", 420, 96, 80);
    d.label(L"If a file exists", 20, 138, 110);
    d.combo(idOverwrite, {L"Ask me", L"Replace it", L"Skip it", L"Keep both (rename)"}, 0, 136, 134, 200);
    if (selected) d.check(idSelected, L"Only the selected items (" + number(selected) + L")", 20, 168, 300, true);
    d.check(idOpen, L"Open the folder when done", 20, 192, 300);
    d.button(IDOK, L"Extract", 316, 226, 88, true);
    d.button(IDCANCEL, L"Cancel", 412, 226, 88);

    auto choosePlace = [&](int id) {
        for (int r : {idHere, idNamed, idCustom}) {
            d.setChecked(r, r == id);
            InvalidateRect(d.control(r), nullptr, TRUE);
        }
    };
    std::optional<ExtractRequest> result;
    bool setting = false; // ignore our own edits of the path box
    d.onCommand = [&](int id, int code) {
        if (id == IDCANCEL) return d.close(IDCANCEL);
        if (id == idHere || id == idNamed) {
            setting = true;
            d.setText(idDest, (id == idHere ? here : named).wstring());
            setting = false;
        }
        if (id == idDest && code == EN_CHANGE && !setting) choosePlace(idCustom);
        // Arrow keys also "click" radio buttons; only open the picker for a deliberate choice.
        const bool arrows = GetKeyState(VK_UP) < 0 || GetKeyState(VK_DOWN) < 0;
        if (id == idBrowse || (id == idCustom && code == BN_CLICKED && !arrows)) {
            if (auto f = pickFolder(d.window(), L"Extract to")) {
                setting = true;
                d.setText(idDest, f->wstring());
                setting = false;
                choosePlace(idCustom);
            }
        }
        if (id != IDOK) return;
        const fs::path dest = d.text(idDest);
        if (!dest.is_absolute()) return showError(d.window(), L"Enter a full folder path, such as C:\\Users\\me\\Files.");
        static const Overwrite kPolicy[] = {Overwrite::Ask, Overwrite::All, Overwrite::Skip, Overwrite::Rename};
        result = ExtractRequest{dest, kPolicy[(std::max)(0, d.selected(idOverwrite))],
                                selected && d.checked(idSelected), d.checked(idOpen)};
        d.close(IDOK);
    };
    d.run();
    return result;
}
}
