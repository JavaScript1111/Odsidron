#include "ui/layout.h"

#include <algorithm>
#include <cctype>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>

namespace guardian::ui {
namespace {

constexpr int kMargin = 8;
constexpr int kHeaderHeight = 30;
constexpr int kLogHeight = 24;
constexpr int kRowHeight = 21;
constexpr int kButtonHeight = 26;

const ValueType kTypes[] = {ValueType::I32, ValueType::F32, ValueType::F64, ValueType::I64,
                            ValueType::U32, ValueType::I16, ValueType::U16, ValueType::I8,
                            ValueType::U8,  ValueType::U64};

const char* kFilterLabels[] = {"= равно", "≠ не равно", "> больше", "< меньше",
                               "↑ выросло", "↓ упало", "≠ изменилось", "= не менялось"};
const char* kFilterNames[] = {"eq", "ne", "gt", "lt", "inc", "dec", "chg", "unc"};

std::string hexAddress(uintptr_t address) {
    char text[32];
    std::snprintf(text, sizeof(text), "0x%" PRIxPTR, address);
    return text;
}

bool containsIgnoreCase(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) return true;
    if (needle.size() > haystack.size()) return false;
    for (std::size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
        bool same = true;
        for (std::size_t j = 0; j < needle.size(); ++j) {
            if (std::tolower(static_cast<unsigned char>(haystack[i + j])) !=
                std::tolower(static_cast<unsigned char>(needle[j]))) {
                same = false;
                break;
            }
        }
        if (same) return true;
    }
    return false;
}

void addWidget(UiModel* model, Rect rect, WidgetKind kind, const std::string& label,
               const std::string& action, bool selected = false) {
    Widget widget;
    widget.rect = rect;
    widget.kind = kind;
    widget.label = label;
    widget.action = action;
    widget.selected = selected;
    model->widgets.push_back(widget);
}

}  // namespace

UiModel buildUi(const Session& session, const UiState& state,
                const std::vector<ProcessEntry>& processes, const std::string& message,
                int width, int height) {
    UiModel model;
    model.status = session.statusLine();
    model.message = message;
    for (const std::string& line : session.scrollback()) model.logLines.push_back(line);

    if (state.collapsed) {
        // Collapsed: just a small always-on-top bar with a way back.
        addWidget(&model, {kMargin, 0, std::max(80, width - 214), kBarHeight}, WidgetKind::Label,
                  "Guardian PC  ·  " + model.status, "noop");
        addWidget(&model, {width - 200, 8, 104, 32}, WidgetKind::Button, "Открыть", "expand");
        addWidget(&model, {width - 90, 8, 82, 32}, WidgetKind::Button, "Выход", "quit");
        return model;
    }

    const int contentTop = kHeaderHeight + 4;
    const int logTop = height - kLogHeight;
    const int contentBottom = logTop - kMargin;
    const int leftWidth = 290;
    const int leftX = kMargin;
    const int rightX = leftX + leftWidth + kMargin;
    const int rightWidth = std::max(320, width - rightX - kMargin);

    addWidget(&model, {kMargin, 0, width - 220, kHeaderHeight}, WidgetKind::Label,
              "Guardian PC  ·  " + model.status, "noop");
    addWidget(&model, {width - 206, 3, 92, 24}, WidgetKind::Button, "Свернуть", "collapse");
    addWidget(&model, {width - 108, 3, 100, 24}, WidgetKind::Button, "Выход", "quit");

    // ---- processes -------------------------------------------------------
    const int processTop = contentTop + 50;
    model.processArea = {leftX, processTop, leftWidth, contentBottom - processTop};
    addWidget(&model, {leftX, contentTop, leftWidth, 22}, WidgetKind::Label,
              "Процессы (нажми, чтобы подключиться)", "noop");
    addWidget(&model, {leftX, contentTop + 22, leftWidth - 92, 24}, WidgetKind::Input,
              state.processFilter.empty() ? "фильтр по имени" : state.processFilter,
              "focus:filter");
    addWidget(&model, {leftX + leftWidth - 88, contentTop + 22, 88, 24}, WidgetKind::Button,
              "Обновить", "refresh");

    std::vector<ProcessEntry> visible;
    for (const ProcessEntry& entry : processes) {
        if (containsIgnoreCase(entry.name, state.processFilter)) visible.push_back(entry);
    }
    const int processRows =
        std::max(kMinProcessRows, (contentBottom - processTop) / kRowHeight);
    model.processRows = static_cast<int>(visible.size());
    const int processScroll =
        std::max(0, std::min(state.processScroll,
                             std::max(0, model.processRows - processRows)));
    for (int row = 0; row < processRows; ++row) {
        const int index = processScroll + row;
        if (index >= model.processRows) break;
        const ProcessEntry& entry = visible[static_cast<std::size_t>(index)];
        const bool current = session.target().isOpen() && session.target().pid() == entry.pid;
        addWidget(&model, {leftX, processTop + row * kRowHeight, leftWidth, kRowHeight - 1},
                  WidgetKind::ProcessRow, std::to_string(entry.pid) + "   " + entry.name,
                  "open:" + std::to_string(entry.pid), current);
    }

    // ---- value type ------------------------------------------------------
    addWidget(&model, {rightX, contentTop, rightWidth, 20}, WidgetKind::Label,
              "Тип значения (в чём игра хранит число)", "noop");
    const int typeWidth = (rightWidth - 4 * 4) / 5;
    for (int i = 0; i < 10; ++i) {
        const int column = i % 5;
        const int row = i / 5;
        addWidget(&model,
                  {rightX + column * (typeWidth + 4), contentTop + 22 + row * 28, typeWidth,
                   kButtonHeight},
                  WidgetKind::ToggleButton, valueName(kTypes[i]),
                  std::string("type:") + valueName(kTypes[i]), session.type() == kTypes[i]);
    }

    // ---- search ----------------------------------------------------------
    const int searchTop = contentTop + 84;
    const int searchButton = 96;
    addWidget(&model, {rightX, searchTop, rightWidth - 2 * (searchButton + 6), 24},
              WidgetKind::Input,
              state.valueText.empty() ? "значение, например 100 или 3.5" : state.valueText,
              "focus:value");
    addWidget(&model,
              {rightX + rightWidth - 2 * (searchButton + 6) + 6, searchTop, searchButton, 24},
              WidgetKind::Button, "Найти", "scan");
    addWidget(&model, {rightX + rightWidth - searchButton, searchTop, searchButton, 24},
              WidgetKind::Button, "Не знаю", "scanany");

    // ---- watch / auto change / pipette ------------------------------------
    const int watchTop = searchTop + 30;
    const bool watching = session.watchEnabled();
    addWidget(&model, {rightX, watchTop, 196, 26}, WidgetKind::ToggleButton,
              watching ? "Следить: вкл" : "Следить: выкл", "watch", watching);
    addWidget(&model, {rightX + 202, watchTop, 214, 26}, WidgetKind::Button,
              "Искать изменение", "autochanged");
    addWidget(&model, {rightX + 422, watchTop, 132, 26}, WidgetKind::Button, "Пипетка (F7)",
              "pick");
    if (rightWidth > 760) {
        addWidget(&model, {rightX + 560, watchTop + 4, rightWidth - 566, 20}, WidgetKind::Label,
                  "«Следить» выкидывает адреса, где число уже не то", "noop");
    }

    // ---- filters ---------------------------------------------------------
    // Eight filters in two rows of four: wide enough for the Russian labels.
    const int filterTop = watchTop + 30;
    const int filterWidth = std::max(80, (rightWidth - 3 * 6) / 4);
    for (int i = 0; i < 8; ++i) {
        const int column = i % 4;
        const int row = i / 4;
        addWidget(&model,
                  {rightX + column * (filterWidth + 6), filterTop + row * 29, filterWidth, 24},
                  WidgetKind::Button, kFilterLabels[i], std::string("next:") + kFilterNames[i]);
    }

    // ---- results ---------------------------------------------------------
    const int resultsTop = filterTop + 2 * 29 + 24;
    const int frozenBlock = 22 + 2 * kRowHeight;
    const int frozenTop = contentBottom - frozenBlock;
    const int replaceRowTop = frozenTop - 36;
    const int selectionRowTop = replaceRowTop - 26;
    model.resultsArea = {rightX, resultsTop, rightWidth, selectionRowTop - 6 - resultsTop};
    const int resultsRows =
        std::max(kMinResultsRows, (selectionRowTop - 6 - resultsTop) / kRowHeight);
    model.resultsRows = resultsRows;

    const std::size_t totalHits = session.scanner().hits().size();
    model.resultsTotal = static_cast<int>(totalHits);
    addWidget(&model, {rightX, resultsTop - 20, rightWidth, 20}, WidgetKind::Label,
              totalHits == 0
                  ? "Результатов пока нет — сделай поиск"
                  : "Результаты: " + std::to_string(totalHits) + " (нажми нужную строку)",
              "noop");
    const int resultsScroll =
        std::max(0, std::min(state.resultsScroll,
                             std::max(0, model.resultsTotal - resultsRows)));
    for (int row = 0; row < resultsRows; ++row) {
        const int index = resultsScroll + row;
        if (index >= model.resultsTotal) break;
        const Hit& hit = session.scanner().hits()[static_cast<std::size_t>(index)];
        addWidget(&model, {rightX, resultsTop + row * kRowHeight, rightWidth, kRowHeight - 1},
                  WidgetKind::HitRow,
                  std::to_string(index + 1) + ".   " + hexAddress(hit.address) + "   = " +
                      formatValue(session.type(), hit.raw),
                  "select:" + std::to_string(index), state.selectedHit == index);
    }

    // ---- what to change it to (bottom) ------------------------------------
    addWidget(&model, {rightX, selectionRowTop, rightWidth, 22}, WidgetKind::Label,
              state.selectedHit >= 0
                  ? "Выбрано: #" + std::to_string(state.selectedHit + 1) + "   " +
                        hexAddress(session.scanner().hits()[static_cast<std::size_t>(
                            state.selectedHit)].address) +
                        "   ·   " + session.regionOfHit(static_cast<std::size_t>(
                                          state.selectedHit))
                  : "Нажми строку результата, чтобы выбрать адрес",
              "noop");

    const int changeButton = 118;
    const int labelWidth = 104;
    addWidget(&model, {rightX, replaceRowTop, labelWidth, 26}, WidgetKind::Label,
              "Заменить на:", "noop");
    addWidget(&model,
              {rightX + labelWidth, replaceRowTop,
               rightWidth - labelWidth - 2 * (changeButton + 6), 26},
              WidgetKind::Input,
              state.replaceText.empty() ? "новое число" : state.replaceText, "focus:replace");
    addWidget(&model, {rightX + rightWidth - 2 * (changeButton + 6), replaceRowTop - 1,
                       changeButton, kButtonHeight},
              WidgetKind::Button, "Заменить", "write");
    addWidget(&model, {rightX + rightWidth - changeButton, replaceRowTop - 1, changeButton,
                       kButtonHeight},
              WidgetKind::Button, "Заморозить", "freeze");

    // ---- frozen -----------------------------------------------------------
    const std::vector<FrozenValue> frozen = session.freezer().entries();
    addWidget(&model, {rightX, frozenTop, std::max(160, rightWidth - 140), 20},
              WidgetKind::Label,
              frozen.empty() ? "Заморожено: пока ничего"
                             : "Заморожено (перезапись каждые 20 мс):",
              "noop");
    if (!frozen.empty()) {
        addWidget(&model, {rightX + rightWidth - 132, frozenTop - 3, 132, kButtonHeight},
                  WidgetKind::Button, "Отпустить всё", "unfreeze:all");
        for (std::size_t i = 0; i < frozen.size() && i < 2; ++i) {
            addWidget(&model,
                      {rightX, frozenTop + 22 + static_cast<int>(i) * kRowHeight, rightWidth,
                       kRowHeight - 1},
                      WidgetKind::FrozenRow,
                      std::to_string(i + 1) + ".   " + hexAddress(frozen[i].address) + "   = " +
                          formatValue(frozen[i].type, frozen[i].raw),
                      "unfreeze:" + std::to_string(i));
        }
    }

    // ---- bottom line ------------------------------------------------------
    std::string last = message;
    if (last.empty() && !model.logLines.empty()) last = model.logLines.back();
    addWidget(&model, {kMargin, logTop + 2, width - 2 * kMargin, kLogHeight - 4},
              WidgetKind::Label, last, "noop");
    return model;
}

const Widget* hitTest(const UiModel& model, int x, int y) {
    for (auto it = model.widgets.rbegin(); it != model.widgets.rend(); ++it) {
        if (it->rect.contains(x, y)) return &(*it);
    }
    return nullptr;
}

std::string actionToCommand(const std::string& action, const Session& session,
                            const UiState& state) {
    (void) session;
    auto after = [&action](const char* prefix) {
        return action.substr(std::string(prefix).size());
    };
    if (action == "scan") {
        return state.valueText.empty() ? std::string() : "scan " + state.valueText;
    }
    if (action == "scanany") return "scan any";
    if (action.rfind("next:", 0) == 0) {
        const std::string filter = after("next:");
        if (state.valueText.empty()) return "next " + filter;
        return "next " + filter + " " + state.valueText;
    }
    if (action.rfind("open:", 0) == 0) return "open " + after("open:");
    if (action.rfind("type:", 0) == 0) return "type " + after("type:");
    if (action == "write" || action == "freeze") {
        if (state.selectedHit < 0 || state.replaceText.empty()) return std::string();
        return action + " " + std::to_string(state.selectedHit + 1) + " " + state.replaceText;
    }
    if (action == "unfreeze:all") return "unfreeze all";
    if (action.rfind("unfreeze:", 0) == 0) {
        const std::size_t index =
            static_cast<std::size_t>(std::strtoul(after("unfreeze:").c_str(), nullptr, 10));
        return "unfreeze " + std::to_string(index + 1);
    }
    // "select:N", "focus:...", "refresh", "hide", "noop" only change the window.
    return std::string();
}

void scrollBy(UiState* state, const UiModel& model, int x, int y, int delta) {
    const int step = delta > 0 ? 3 : -3;
    if (model.resultsArea.contains(x, y)) {
        state->resultsScroll = std::max(0, state->resultsScroll + step);
    } else if (model.processArea.contains(x, y)) {
        state->processScroll = std::max(0, state->processScroll + step);
    }
}

}  // namespace guardian::ui
