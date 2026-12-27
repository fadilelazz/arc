// OLE drag and drop in both directions.
#pragma once
#include "../core/arc.h"
#include <windows.h>
#include <functional>
#include <vector>

namespace arc::ui {

// Accepts files dropped on `window`. `accept` says whether a drop is welcome right now.
bool registerDropTarget(HWND window, std::function<bool()> accept,
                        std::function<void(std::vector<fs::path>)> dropped);

// Drags `files` out as a copy. The files need not exist yet: `materialize` is called once, when the
// user releases the button over a target that accepts them, and returns false to abandon the drop.
void dragFilesOut(const std::vector<fs::path>& files, const std::function<bool()>& materialize);
}
