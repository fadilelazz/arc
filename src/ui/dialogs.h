// arc's dialogs, system pickers, and the worker-thread runner with its progress window.
#pragma once
#include "dialog.h"
#include "../core/arc.h"
#include <memory>
#include <optional>

namespace arc::ui {

std::wstring widen(const std::string& utf8Text);
std::wstring number(uint64_t n);
std::wstring bytes(uint64_t n);

// ---- Messages ---------------------------------------------------------------
void showError(HWND owner, const std::wstring& message);
bool confirm(HWND owner, const std::wstring& title, const std::wstring& message);
// Returns the index of the chosen button, or -1 if dismissed.
int choose(HWND owner, const std::wstring& title, const std::wstring& message, const std::vector<std::wstring>& buttons);

// ---- System pickers ---------------------------------------------------------
std::vector<fs::path> pickFiles(HWND owner, const wchar_t* title, bool multiple);
std::optional<fs::path> pickFolder(HWND owner, const wchar_t* title);
std::optional<fs::path> pickSaveFile(HWND owner, const std::wstring& suggestedName, bool confirmReplace = false);

std::optional<std::wstring> askPassword(HWND owner, bool wrong);
// A new name for a file or folder inside an archive.
std::optional<std::wstring> askName(HWND owner, const std::wstring& current, bool isFolder);
Answer askOverwrite(HWND owner, const fs::path& file);

// ---- Add and extract --------------------------------------------------------
struct AddRequest {
    fs::path out;
    CreateOptions options;
};
std::optional<AddRequest> showAddDialog(HWND owner, const std::vector<fs::path>& inputs, const fs::path& suggested);

struct ExtractRequest {
    fs::path destination;
    Overwrite overwrite = Overwrite::Ask;
    bool selectedOnly = false, openAfter = false;
};
std::optional<ExtractRequest> showExtractDialog(HWND owner, const fs::path& archive, const std::wstring& folderName,
                                                size_t selected);

// ---- Reports ----------------------------------------------------------------
struct Row {
    std::vector<std::wstring> cells;
};
// A verdict line above a table, with Copy and Save buttons.
void showReport(HWND owner, const std::wstring& title, const std::wstring& verdict,
                const std::vector<std::pair<std::wstring, int>>& columns, const std::vector<Row>& rows);

struct InfoRequest {
    std::wstring title, comment;
    std::vector<std::pair<std::wstring, std::wstring>> properties;
    bool canEditComment = false;
    std::function<std::optional<std::wstring>(HWND)> sha256;               // of the archive file
    std::function<bool(HWND, const std::wstring& comment)> saveComment;
};
void showInfoDialog(HWND owner, const InfoRequest& info);

// ---- Runner -----------------------------------------------------------------
// Runs `work` on a worker thread while this thread keeps pumping messages. A progress window with
// Pause and Cancel appears if it takes longer than a moment. The worker may use callbacks() to ask
// questions. Exceptions thrown by `work` are rethrown here.
class Runner {
public:
    Control control;
    Callbacks callbacks(); // progress/password/overwrite wired to the UI; safe to keep
    void run(HWND owner, const std::wstring& title, const std::function<void()>& work);
    bool busy() const { return busy_; }
    bool lowPriority = false;
    std::function<void(bool)> onLowPriority;
    // Called on the UI thread; `owner` is the window the prompt must belong to.
    std::function<std::optional<std::wstring>(HWND owner, int attempt)> password;
    // Set while running inside a drag-and-drop: OLE owns the mouse then, so only Esc can cancel.
    bool duringDrag = false;

private:
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    void onUi(const std::function<void()>& f);
    void showWindow(HWND owner, const std::wstring& title);
    void refresh();
    void applyPriority(bool low);

    HWND owner_ = nullptr, sink_ = nullptr;
    std::unique_ptr<Dialog> window_;
    std::atomic<uint64_t> done_{0}, total_{0}, in_{0}, out_{0};
    uint64_t started_ = 0, pausedAt_ = 0, pausedFor_ = 0;
    bool busy_ = false;
};
// Draws the progress window with sample values (CI screenshots).
void showProgressSample(HWND owner);
}
