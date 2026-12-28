// Messages, password and overwrite prompts, reports, archive info.
#include "dialogs.h"
#include <shlwapi.h>
#include <algorithm>

namespace arc::ui {

std::wstring widen(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
std::wstring number(uint64_t n) {
    std::wstring s = std::to_wstring(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), L",");
    return s;
}
std::wstring bytes(uint64_t n) {
    wchar_t b[64] = L"";
    StrFormatByteSizeW(static_cast<LONGLONG>(n), b, 64);
    return b;
}

int choose(HWND owner, const std::wstring& title, const std::wstring& message,
           const std::vector<std::wstring>& buttons) {
    constexpr int kWidth = 460, kPad = 20;
    const int titleH = textHeight(owner, title, kWidth - 2 * kPad);
    const int textH = message.empty() ? 0 : textHeight(owner, message, kWidth - 2 * kPad);

    // Buttons flow right to left and wrap onto further rows when needed.
    struct Place { int x, y, w; };
    std::vector<Place> places;
    std::vector<int> widths;
    for (auto& b : buttons) widths.push_back((std::max)(88, static_cast<int>(Canvas::measure(b, 12.5f)) + 32));
    int rows = 0;
    for (size_t first = 0; first < buttons.size(); ++rows) {
        size_t last = first;
        int total = widths[first];
        while (last + 1 < buttons.size() && total + 8 + widths[last + 1] <= kWidth - 2 * kPad) total += 8 + widths[++last];
        int x = kWidth - kPad - total;
        for (size_t i = first; i <= last; ++i) {
            places.push_back({x, rows * 36, widths[i]});
            x += widths[i] + 8;
        }
        first = last + 1;
    }
    const int top = kPad + titleH + (textH ? textH + 10 : 0) + 18;

    Dialog d(owner, L"ARC", kWidth, top + rows * 36 + 8);
    d.label(title, kPad, kPad, kWidth - 2 * kPad, titleH);
    if (textH) d.label(message, kPad, kPad + titleH + 10, kWidth - 2 * kPad, textH);
    for (size_t i = 0; i < buttons.size(); ++i)
        d.button(100 + static_cast<int>(i), buttons[i], places[i].x, top + places[i].y, places[i].w, i == 0);
    const int r = d.run();
    return r >= 100 ? r - 100 : -1;
}
void showError(HWND owner, const std::wstring& message) { choose(owner, L"Something went wrong", message, {L"OK"}); }
bool confirm(HWND owner, const std::wstring& title, const std::wstring& message) {
    return choose(owner, title, message, {L"No", L"Yes"}) == 1; // Enter means No
}

std::optional<std::wstring> askPassword(HWND owner, bool wrong) {
    Dialog d(owner, L"Password required", 360, 150);
    d.label(wrong ? L"Wrong password. Try again:" : L"Enter the archive password:", 20, 16, 320);
    d.edit(11, L"", 20, 40, 320, 24, ES_PASSWORD | ES_AUTOHSCROLL);
    d.check(10, L"Show password", 20, 74, 200);
    d.button(IDOK, L"OK", 156, 108, 88, true);
    d.button(IDCANCEL, L"Cancel", 252, 108, 88);
    std::optional<std::wstring> result;
    d.onCommand = [&](int id, int) {
        if (id == 10) {
            SendMessageW(d.control(11), EM_SETPASSWORDCHAR, d.checked(10) ? 0 : 0x2022, 0);
            InvalidateRect(d.control(11), nullptr, TRUE);
        }
        if (id == IDOK) { result = d.text(11); d.close(IDOK); }
        if (id == IDCANCEL) d.close(IDCANCEL);
    };
    d.run();
    return result;
}

std::optional<std::wstring> askName(HWND owner, const std::wstring& current, bool isFolder) {
    Dialog d(owner, L"Rename", 420, 126);
    d.label(isFolder ? L"New folder name:" : L"New file name:", 20, 16, 380);
    HWND edit = d.edit(11, current, 20, 40, 380);
    // Preselect the name without its extension, as Explorer does.
    const size_t dot = current.rfind(L'.');
    SendMessageW(edit, EM_SETSEL, 0, isFolder || dot == std::wstring::npos || !dot ? -1 : static_cast<LPARAM>(dot));
    d.button(IDOK, L"Rename", 216, 84, 88, true);
    d.button(IDCANCEL, L"Cancel", 312, 84, 88);
    std::optional<std::wstring> result;
    d.onCommand = [&](int id, int) {
        if (id == IDOK) {
            const std::wstring name = d.text(11);
            if (!validEntryName(name)) {
                showError(d.window(), L"A name cannot be empty, end in a dot or space, be a Windows device name, "
                                      L"or contain  < > : \" / \\ | ? *");
                return;
            }
            result = name;
            d.close(IDOK);
        }
        if (id == IDCANCEL) d.close(IDCANCEL);
    };
    d.run();
    return result;
}

Answer askOverwrite(HWND owner, const fs::path& file) {
    std::wstring detail = file.wstring();
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    if (!ec) detail += L"\nExisting file: " + bytes(size);
    switch (choose(owner, L"A file with this name already exists. Replace it?", detail,
                   {L"Skip", L"Replace", L"Keep both", L"Replace all", L"Skip all", L"Cancel"})) {
        case 0: return Answer::No;
        case 1: return Answer::Yes;
        case 2: return Answer::Rename;
        case 3: return Answer::YesToAll;
        case 4: return Answer::NoToAll;
        default: return Answer::Cancel;
    }
}

void showReport(HWND owner, const std::wstring& title, const std::wstring& verdict,
                const std::vector<std::pair<std::wstring, int>>& columns, const std::vector<Row>& rows) {
    Dialog d(owner, title, 760, 460);
    d.label(verdict, 16, 14, 728, 36);
    HWND list = d.list(20, columns, 16, 54, 728, 354, LVS_OWNERDATA);
    ListView_SetItemCountEx(list, static_cast<int>(rows.size()), 0);
    d.button(30, L"Copy", 456, 420, 88);
    d.button(31, L"Save...", 552, 420, 88);
    d.button(IDCANCEL, L"Close", 656, 420, 88, true);

    auto asText = [&] {
        std::wstring t = verdict + L"\r\n\r\n";
        for (size_t i = 0; i < columns.size(); ++i) t += (i ? L"\t" : L"") + columns[i].first;
        for (auto& row : rows) {
            t += L"\r\n";
            for (size_t i = 0; i < row.cells.size(); ++i) t += (i ? L"\t" : L"") + row.cells[i];
        }
        return t + L"\r\n";
    };
    d.onNotify = [&](NMHDR* h) -> LRESULT {
        if (h->code == LVN_GETDISPINFOW) {
            auto* info = reinterpret_cast<NMLVDISPINFOW*>(h);
            const size_t r = static_cast<size_t>(info->item.iItem), c = static_cast<size_t>(info->item.iSubItem);
            if ((info->item.mask & LVIF_TEXT) && r < rows.size() && c < rows[r].cells.size())
                lstrcpynW(info->item.pszText, rows[r].cells[c].c_str(), info->item.cchTextMax);
        }
        return 0;
    };
    d.onCommand = [&](int id, int) {
        if (id == 30) copyToClipboard(d.window(), asText());
        if (id == 31) {
            if (auto path = pickSaveFile(d.window(), L"report.txt", true)) {
                const std::string out = "\xEF\xBB\xBF" + utf8(fs::path(asText()));
                File f;
                if (!f.create(*path) || !f.write(out.data(), static_cast<uint32_t>(out.size())))
                    showError(d.window(), L"Could not save the report.");
            }
        }
        if (id == IDCANCEL) d.close(IDCANCEL);
    };
    d.run();
}

void showInfoDialog(HWND owner, const InfoRequest& info) {
    const bool comments = info.canEditComment || !info.comment.empty();
    const int listH = 250, height = 16 + listH + (comments ? 118 : 0) + 56;
    Dialog d(owner, info.title, 560, height);
    HWND list = d.list(20, {{L"Property", 150}, {L"Value", 355}}, 16, 16, 528, listH, LVS_NOSORTHEADER);
    int row = 0;
    auto add = [&](const std::wstring& name, const std::wstring& value) {
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = row;
        item.pszText = const_cast<wchar_t*>(name.c_str());
        ListView_InsertItem(list, &item);
        ListView_SetItemText(list, row, 1, const_cast<wchar_t*>(value.c_str()));
        return row++;
    };
    for (auto& [name, value] : info.properties) add(name, value);
    const int hashRow = add(L"SHA-256 (archive)", L"Not calculated");

    // Edit controls need CR LF line ends.
    std::wstring comment;
    for (wchar_t c : info.comment) {
        if (c == L'\n' && (comment.empty() || comment.back() != L'\r')) comment += L'\r';
        comment += c;
    }
    if (comments) {
        d.label(info.canEditComment ? L"Comment" : L"Comment (read-only)", 16, listH + 26, 200);
        d.edit(21, comment, 16, listH + 46, 528, 80,
               ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | WS_VSCROLL | (info.canEditComment ? 0 : ES_READONLY));
    }
    const int y = height - 44;
    d.button(30, L"Calculate SHA-256", 16, y, 140);
    d.button(31, L"Copy all", 164, y, 88);
    if (info.canEditComment) d.button(32, L"Save comment", 328, y, 120);
    d.button(IDCANCEL, L"Close", 456, y, 88, true);

    std::wstring hash;
    d.onCommand = [&](int id, int) {
        if (id == 30 && info.sha256) {
            if (auto h = info.sha256(d.window())) {
                hash = *h;
                ListView_SetItemText(list, hashRow, 1, const_cast<wchar_t*>(hash.c_str()));
                d.setText(30, L"Copy SHA-256");
                InvalidateRect(d.control(30), nullptr, TRUE);
            }
        } else if (id == 30) return;
        if (id == 31) {
            std::wstring t;
            for (auto& [name, value] : info.properties) t += name + L": " + value + L"\r\n";
            if (!hash.empty()) t += L"SHA-256: " + hash + L"\r\n";
            copyToClipboard(d.window(), t);
        }
        if (id == 32 && info.saveComment && info.saveComment(d.window(), d.text(21))) d.close(IDOK);
        if (id == IDCANCEL) d.close(IDCANCEL);
    };
    // A second click on the hash button copies it.
    auto compute = d.onCommand;
    d.onCommand = [&, compute](int id, int code) {
        if (id == 30 && !hash.empty()) copyToClipboard(d.window(), hash);
        else compute(id, code);
    };
    d.run();
}
}
