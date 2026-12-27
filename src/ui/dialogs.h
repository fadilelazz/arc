// Pickers, small dialogs and the worker-thread runner with its progress window.
#pragma once
#include "../core/arc.h"
#include <windows.h>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace arc::ui {

std::wstring widen(const std::string& utf8Text);

void showError(HWND owner, const std::wstring& message);
bool confirm(HWND owner, const std::wstring& title, const std::wstring& message);
// Returns the index of the chosen button, or -1 if dismissed.
int choose(HWND owner, const std::wstring& title, const std::wstring& message, const std::vector<std::wstring>& buttons);

std::vector<fs::path> pickFiles(HWND owner, const wchar_t* title, bool multiple);
std::optional<fs::path> pickFolder(HWND owner, const wchar_t* title);
std::optional<fs::path> pickSaveArchive(HWND owner, const std::wstring& suggestedName);

std::optional<std::wstring> askPassword(HWND owner, bool wrong);
Answer askOverwrite(HWND owner, const fs::path& file);

// Runs `work` on a worker thread while this thread keeps pumping messages. A progress window with
// Pause and Cancel appears if it takes longer than a moment. The worker may use onUi() to ask
// questions. Exceptions thrown by `work` are rethrown here.
class Runner {
public:
    Control control;
    Callbacks callbacks(); // progress/password/overwrite wired to the UI; safe to keep
    void run(HWND owner, const std::wstring& title, const std::function<void()>& work);
    bool busy() const { return busy_; }
    bool lowPriority = false;
    std::function<std::optional<std::wstring>(int)> password; // called on the UI thread

private:
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    void onUi(const std::function<void()>& f);
    void showWindow(HWND owner, const std::wstring& title);
    void refresh();

    HWND owner_ = nullptr, window_ = nullptr, bar_ = nullptr, label_ = nullptr, pause_ = nullptr, sink_ = nullptr;
    std::atomic<uint64_t> done_{0}, total_{0}, in_{0}, out_{0};
    uint64_t started_ = 0;
    bool busy_ = false;
};
}
