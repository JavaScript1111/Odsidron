#pragma once

#include <string>
#include <vector>

#include "guardian/process.h"
#include "guardian/session.h"

// Pure layout + actions for the overlay window: no Win32 here, so the widget
// tree and every button press can be unit tested on any platform.
namespace guardian::ui {

struct Rect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    bool contains(int px, int py) const {
        return px >= x && px < x + w && py >= y && py < y + h;
    }
};

enum class WidgetKind {
    Label,
    Panel,
    Button,
    ToggleButton,
    HitRow,
    ProcessRow,
    FrozenRow,
    Input,
};

struct Widget {
    Rect rect;
    WidgetKind kind = WidgetKind::Label;
    std::string label;
    // "open:1234", "type:f32", "scan", "next:eq", "write", "select:3", ...
    std::string action;
    bool selected = false;
    bool highlighted = false;
};

struct UiState {
    std::string processFilter;
    std::string valueText;    // what we are looking for
    std::string replaceText;  // what to put into the selected address
    int focus = 0;  // 0 - none, 1 - process filter, 2 - value, 3 - replace
    int resultsScroll = 0;
    int processScroll = 0;
    int selectedHit = -1;
    bool collapsed = false;  // collapsed = a small bar with "Открыть"
};

struct UiModel {
    std::vector<Widget> widgets;
    std::vector<std::string> logLines;
    std::string status;
    std::string message;
    Rect resultsArea;
    Rect processArea;
    int resultsRows = 0;
    int processRows = 0;
    int resultsTotal = 0;
};

constexpr int kDefaultWidth = 980;
constexpr int kDefaultHeight = 700;
constexpr int kBarWidth = 600;
constexpr int kBarHeight = 48;
constexpr int kMinResultsRows = 3;
constexpr int kMinProcessRows = 3;

UiModel buildUi(const Session& session, const UiState& state,
                const std::vector<ProcessEntry>& processes, const std::string& message,
                int width, int height);

// Clicking a widget turns into one command for the Session ("" = nothing to run).
std::string actionToCommand(const std::string& action, const Session& session,
                            const UiState& state);

// The widget under the cursor, or nullptr.
const Widget* hitTest(const UiModel& model, int x, int y);

// Wheel scrolling: which list the cursor is over and how much to scroll by.
void scrollBy(UiState* state, const UiModel& model, int x, int y, int delta);

}  // namespace guardian::ui
