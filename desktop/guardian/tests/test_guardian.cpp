// Unit tests for the value/filter layer, plus an end-to-end test that attaches
// to a real child process, finds its variables, edits them and keeps one frozen.

#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "guardian/freezer.h"
#include "guardian/process.h"
#include "guardian/scanner.h"
#include "guardian/session.h"
#include "guardian/value.h"
#include "ui/layout.h"

#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

int g_failures = 0;
int g_checks = 0;

void check(bool condition, const std::string& what) {
    ++g_checks;
    if (!condition) {
        ++g_failures;
        std::printf("  FAIL %s\n", what.c_str());
    }
}

// ---------------------------------------------------------------------------
// value layer
// ---------------------------------------------------------------------------
void testValues() {
    std::printf("value layer\n");
    uint64_t raw = 0;

    check(guardian::valueSize(guardian::ValueType::I32) == 4, "i32 is 4 bytes");
    check(guardian::valueSize(guardian::ValueType::F64) == 8, "f64 is 8 bytes");
    check(guardian::valueSize(guardian::ValueType::U8) == 1, "u8 is 1 byte");

    check(guardian::parseValue(guardian::ValueType::I32, "100", &raw), "parse i32");
    check(guardian::formatValue(guardian::ValueType::I32, raw) == "100", "format i32");
    check(guardian::parseValue(guardian::ValueType::I32, "-7", &raw), "parse negative i32");
    check(guardian::formatValue(guardian::ValueType::I32, raw) == "-7", "format negative i32");

    check(!guardian::parseValue(guardian::ValueType::I8, "300", &raw), "i8 overflow rejected");
    check(!guardian::parseValue(guardian::ValueType::U8, "-1", &raw), "u8 negative rejected");
    check(guardian::parseValue(guardian::ValueType::U8, "255", &raw), "u8 max accepted");
    check(!guardian::parseValue(guardian::ValueType::I32, "abc", &raw), "text rejected");

    check(guardian::parseValue(guardian::ValueType::F32, "1234.5", &raw), "parse f32");
    check(guardian::formatValue(guardian::ValueType::F32, raw) == "1234.5", "format f32");
    check(guardian::parseValue(guardian::ValueType::F64, "-0.25", &raw), "parse f64");
    check(guardian::formatValue(guardian::ValueType::F64, raw) == "-0.25", "format f64");

    uint64_t a = 0;
    uint64_t b = 0;
    guardian::parseValue(guardian::ValueType::I32, "5", &a);
    guardian::parseValue(guardian::ValueType::I32, "9", &b);
    check(guardian::compareValue(guardian::ValueType::I32, a, b) < 0, "5 < 9");
    check(guardian::compareValue(guardian::ValueType::I32, b, a) > 0, "9 > 5");
    check(guardian::compareValue(guardian::ValueType::I32, a, a) == 0, "5 == 5");

    guardian::parseValue(guardian::ValueType::F32, "1.5", &a);
    guardian::parseValue(guardian::ValueType::F32, "1.25", &b);
    check(guardian::compareValue(guardian::ValueType::F32, a, b) > 0, "1.5 > 1.25");

    guardian::ValueType type = guardian::ValueType::U8;
    check(guardian::valueTypeFromName("f32", &type) && type == guardian::ValueType::F32,
          "type names parse");
    check(guardian::valueTypeFromName("float", &type) && type == guardian::ValueType::F32,
          "float alias");
    check(!guardian::valueTypeFromName("nonsense", &type), "unknown type rejected");

    std::string number;
    check(guardian::extractNumber("Здоровье: 52/100", &number) && number == "52",
          "число из текста окна");
    check(guardian::extractNumber("Уровень 7", &number) && number == "7", "число без двоеточия");
    check(guardian::extractNumber("мана 3.5", &number) && number == "3.5", "дробное из текста");
    check(guardian::extractNumber("-12 hp", &number) && number == "-12", "минус из текста");
    check(!guardian::extractNumber("нет тут чисел", &number), "текст без чисел");
    check(!guardian::extractNumber("", &number), "пустой текст");

    guardian::FilterKind kind = guardian::FilterKind::Equal;
    check(guardian::filterFromName("inc", &kind) && kind == guardian::FilterKind::Increased,
          "filter alias inc");
    check(guardian::filterFromName(">", &kind) && kind == guardian::FilterKind::Greater,
          "filter alias >");
    check(!guardian::filterFromName("wat", &kind), "unknown filter rejected");
}

// ---------------------------------------------------------------------------
// command pipeline without a target
// ---------------------------------------------------------------------------
void testSessionBasics() {
    std::printf("session commands\n");
    guardian::Session session;

    check(session.execute("help").find("scan") != std::string::npos, "help mentions scan");
    check(session.execute("watch on").rfind("error:", 0) == 0,
          "watch without a scan explains what to do");
    check(!session.watchEnabled(), "watch stays off without results");
    check(session.execute("scan 5").rfind("error:", 0) == 0, "scan without target is an error");
    check(session.execute("write 1 2").rfind("error:", 0) == 0, "write without target is an error");
    check(session.execute("type f32") == "value type: f32", "type switches");
    check(session.execute("type nonsense").rfind("error:", 0) == 0, "bad type is an error");
    check(session.execute("nonsense").rfind("error:", 0) == 0, "unknown command is an error");
    check(session.execute("open nonexistent-process-xyz").rfind("error:", 0) == 0,
          "opening a missing process is an error");
    check(!session.scrollback().empty(), "scrollback records output");
    check(session.statusLine().find("no process") != std::string::npos, "status shows no process");
}

void testUiModel() {
    std::printf("overlay widgets\n");
    guardian::Session session;
    guardian::ui::UiState state;

    std::vector<guardian::ProcessEntry> processes;
    processes.push_back({4242, "game.exe"});
    processes.push_back({777, "browser.exe"});

    guardian::ui::UiModel model = guardian::ui::buildUi(
        session, state, processes, "готово", guardian::ui::kDefaultWidth,
        guardian::ui::kDefaultHeight);
    check(!model.widgets.empty(), "the window has widgets");

    // Everything stays inside the window and rows never overlap the logo line.
    for (const guardian::ui::Widget& widget : model.widgets) {
        check(widget.rect.x >= 0 && widget.rect.y >= 0 &&
                  widget.rect.x + widget.rect.w <= guardian::ui::kDefaultWidth &&
                  widget.rect.y + widget.rect.h <= guardian::ui::kDefaultHeight,
              "widget fits the window: " + widget.label);
        check(widget.rect.w > 0 && widget.rect.h > 0, "widget has an area: " + widget.label);
    }

    // Buttons are reachable by their label and clicks map to commands.
    const guardian::ui::Widget* scanButton = nullptr;
    const guardian::ui::Widget* f32Button = nullptr;
    const guardian::ui::Widget* processRow = nullptr;
    for (const guardian::ui::Widget& widget : model.widgets) {
        if (widget.label == "Найти") scanButton = &widget;
        if (widget.label == "f32") f32Button = &widget;
        if (widget.action == "open:4242") processRow = &widget;
    }
    check(scanButton != nullptr, "the search button exists");
    check(f32Button != nullptr, "the f32 type button exists");
    check(processRow != nullptr, "the process list shows the game");

    if (scanButton) {
        const guardian::ui::Widget* hit = guardian::ui::hitTest(
            model, scanButton->rect.x + 3, scanButton->rect.y + 3);
        check(hit == scanButton, "hit testing finds the search button");
        check(guardian::ui::actionToCommand(scanButton->action, session, state).empty(),
              "search with an empty field does nothing");
    }
    if (processRow) {
        check(guardian::ui::actionToCommand(processRow->action, session, state) == "open 4242",
              "clicking a process attaches to it");
    }
    if (f32Button) {
        check(guardian::ui::actionToCommand(f32Button->action, session, state) == "type f32",
              "clicking f32 switches the value type");
    }

    state.valueText = "100";
    check(guardian::ui::actionToCommand("scan", session, state) == "scan 100", "search command");
    check(guardian::ui::actionToCommand("next:dec", session, state) == "next dec 100",
          "filter command keeps the value");
    check(guardian::ui::actionToCommand("next:inc", session, state) == "next inc 100",
          "relative filter command");
    state.replaceText = "500";
    check(guardian::ui::actionToCommand("write", session, state).empty(),
          "replace needs a selected row");
    state.selectedHit = 2;
    check(guardian::ui::actionToCommand("write", session, state) == "write 3 500",
          "Замена берёт число из поля «Заменить на», а не из поиска");
    check(guardian::ui::actionToCommand("freeze", session, state) == "freeze 3 500",
          "freeze works on the selected row");
    check(guardian::ui::actionToCommand("unfreeze:all", session, state) == "unfreeze all",
          "release all");
    check(guardian::ui::actionToCommand("unfreeze:1", session, state) == "unfreeze 2",
          "release one");
    check(guardian::ui::actionToCommand("select:1", session, state).empty(),
          "selecting a row only touches the window");
    check(guardian::ui::actionToCommand("hide", session, state).empty(),
          "hide is a window action");

    // The bottom block offers the change field and the two buttons.
    bool sawReplaceField = false;
    bool sawReplaceButton = false;
    bool sawFreezeButton = false;
    for (const guardian::ui::Widget& widget : model.widgets) {
        if (widget.action == "focus:replace") sawReplaceField = true;
        if (widget.label == "Заменить") sawReplaceButton = true;
        if (widget.label == "Заморозить") sawFreezeButton = true;
    }
    check(sawReplaceField && sawReplaceButton && sawFreezeButton,
          "внизу есть поле «Заменить на» и кнопки «Заменить» / «Заморозить»");

    bool sawWatch = false;
    bool sawAutoChange = false;
    bool sawPick = false;
    for (const guardian::ui::Widget& widget : model.widgets) {
        if (widget.action == "watch") sawWatch = true;
        if (widget.action == "autochanged") sawAutoChange = true;
        if (widget.action == "pick") sawPick = true;
    }
    check(sawWatch, "есть кнопка «Следить»");
    check(sawAutoChange, "есть кнопка «Искать изменение»");
    check(sawPick, "есть кнопка «Пипетка»");
    check(guardian::ui::actionToCommand("watch", session, state).empty(),
          "«Следить» - это режим окна, а не команда");
    check(guardian::ui::actionToCommand("pick", session, state).empty(),
          "«Пипетка» - тоже действие окна");

    // Collapsed: only the small bar with Открыть / Выход, nothing else.
    guardian::ui::UiState collapsed;
    collapsed.collapsed = true;
    guardian::ui::UiModel bar = guardian::ui::buildUi(
        session, collapsed, processes, "", guardian::ui::kBarWidth, guardian::ui::kBarHeight);
    check(bar.widgets.size() == 3, "свёрнутое окно — это одна плашка из трёх элементов");
    bool sawOpen = false;
    bool sawQuit = false;
    for (const guardian::ui::Widget& widget : bar.widgets) {
        check(widget.rect.x >= 0 && widget.rect.y >= 0 &&
                  widget.rect.x + widget.rect.w <= guardian::ui::kBarWidth &&
                  widget.rect.y + widget.rect.h <= guardian::ui::kBarHeight,
              "элемент плашки влезает в плашку: " + widget.label);
        if (widget.action == "expand") sawOpen = true;
        if (widget.action == "quit") sawQuit = true;
    }
    check(sawOpen, "в плашке есть кнопка «Открыть»");
    check(sawQuit, "в плашке есть кнопка «Выход»");

    const guardian::ui::Widget* openButton = nullptr;
    for (const guardian::ui::Widget& widget : bar.widgets) {
        if (widget.action == "expand") openButton = &widget;
    }
    if (openButton) {
        const guardian::ui::Widget* hit =
            guardian::ui::hitTest(bar, openButton->rect.x + 4, openButton->rect.y + 4);
        check(hit == openButton, "hit testing finds «Открыть»");
        check(guardian::ui::actionToCommand("expand", session, collapsed).empty(),
              "«Открыть» is a window action");
    }
    check(guardian::ui::actionToCommand("collapse", session, state).empty(),
          "«Свернуть» is a window action too");

    // The filter narrows the visible process rows.
    guardian::ui::UiState filtered;
    filtered.processFilter = "br";
    guardian::ui::UiModel filteredModel = guardian::ui::buildUi(
        session, filtered, processes, "", guardian::ui::kDefaultWidth,
        guardian::ui::kDefaultHeight);
    bool sawGame = false;
    bool sawBrowser = false;
    for (const guardian::ui::Widget& widget : filteredModel.widgets) {
        if (widget.action == "open:4242") sawGame = true;
        if (widget.action == "open:777") sawBrowser = true;
    }
    check(!sawGame && sawBrowser, "the process filter hides non matching rows");

    // Scrolling stays inside the list.
    guardian::ui::UiState scrolled;
    guardian::ui::scrollBy(&scrolled, model, model.resultsArea.x + 5,
                           model.resultsArea.y + 5, -120);
    check(scrolled.resultsScroll == 0, "scroll never goes negative");
}

#ifndef _WIN32
// ---------------------------------------------------------------------------
// end to end against a real process
// ---------------------------------------------------------------------------
struct Child {
    pid_t pid = -1;
    FILE* toChild = nullptr;
    FILE* fromChild = nullptr;
};

bool startChild(const char* path, Child* child) {
    int toChildPipe[2] = {-1, -1};
    int fromChildPipe[2] = {-1, -1};
    if (pipe(toChildPipe) != 0 || pipe(fromChildPipe) != 0) return false;
    pid_t pid = fork();
    if (pid < 0) return false;
    if (pid == 0) {
        dup2(toChildPipe[0], STDIN_FILENO);
        dup2(fromChildPipe[1], STDOUT_FILENO);
        close(toChildPipe[0]);
        close(toChildPipe[1]);
        close(fromChildPipe[0]);
        close(fromChildPipe[1]);
        execl(path, path, static_cast<char*>(nullptr));
        _exit(127);
    }
    close(toChildPipe[0]);
    close(fromChildPipe[1]);
    child->pid = pid;
    child->toChild = fdopen(toChildPipe[1], "w");
    child->fromChild = fdopen(fromChildPipe[0], "r");
    if (!child->toChild || !child->fromChild) return false;
    char line[256] = {0};
    if (!std::fgets(line, sizeof(line), child->fromChild)) return false;
    return std::strncmp(line, "ready", 5) == 0;
}

std::string ask(Child* child, const char* command) {
    std::fprintf(child->toChild, "%s\n", command);
    std::fflush(child->toChild);
    char line[512] = {0};
    if (!std::fgets(line, sizeof(line), child->fromChild)) return {};
    return line;
}

void stopChild(Child* child) {
    if (!child->toChild) return;
    std::fprintf(child->toChild, "quit\n");
    std::fflush(child->toChild);
    int status = 0;
    waitpid(child->pid, &status, 0);
    std::fclose(child->toChild);
    std::fclose(child->fromChild);
    child->toChild = nullptr;
}

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

std::size_t indexOfAddress(const std::vector<guardian::Hit>& hits, uintptr_t address) {
    for (std::size_t i = 0; i < hits.size(); ++i) {
        if (hits[i].address == address) return i;
    }
    return hits.size();
}

void testAgainstProcess(const char* targetPath) {
    std::printf("end to end against a live process\n");
    Child child;
    if (!startChild(targetPath, &child)) {
        check(false, "start the helper process");
        return;
    }

    guardian::Session session;
    const std::string attached = session.execute("open " + std::to_string(child.pid));
    check(attached.rfind("attached to pid", 0) == 0, "attach to the helper: " + attached);
    if (!session.target().isOpen()) {
        stopChild(&child);
        return;
    }
    check(session.statusLine().find("pid " + std::to_string(child.pid)) != std::string::npos,
          "status names the process");

    // --- the same scan driven through the overlay widgets ------------------
    guardian::ui::UiState uiState;
    uiState.valueText = "987654321";
    guardian::ui::UiModel model = guardian::ui::buildUi(
        session, uiState, {}, "", guardian::ui::kDefaultWidth, guardian::ui::kDefaultHeight);
    const guardian::ui::Widget* findButton = nullptr;
    for (const guardian::ui::Widget& widget : model.widgets) {
        if (widget.label == "Найти") findButton = &widget;
    }
    check(findButton != nullptr, "the window has a search button while attached");
    session.execute("type i32");
    if (findButton) {
        session.execute(guardian::ui::actionToCommand(findButton->action, session, uiState));
    }
    check(session.scanner().hits().size() >= 1,
          "the button-driven search finds the live value");

    // --- int32 exact scan, then find which hit is the health variable ------
    session.execute("type i32");
    const std::string scanned = session.execute("scan 987654321");
    check(session.scanner().hits().size() >= 1, "int scan finds the health value: " + scanned);

    uintptr_t healthAddress = 0;
    std::size_t healthIndex = session.scanner().hits().size();
    for (std::size_t i = 0; i < session.scanner().hits().size() && healthAddress == 0; ++i) {
        const std::string wrote =
            session.execute("write " + std::to_string(i + 1) + " 4242");
        const std::string state = ask(&child, "check");
        if (contains(wrote, "wrote") && contains(state, "health 4242")) {
            healthAddress = session.scanner().hits()[i].address;
            healthIndex = i;
        }
    }
    check(healthAddress != 0, "a write reaches the live variable");
    if (healthAddress == 0) {
        stopChild(&child);
        return;
    }

    // --- next scan keeps addresses that match the new value ----------------
    const std::string kept = session.execute("next eq 4242");
    check(indexOfAddress(session.scanner().hits(), healthAddress) != session.scanner().hits().size(),
          "next eq keeps the address: " + kept);

    // --- freeze (real time editing) ---------------------------------------
    healthIndex = indexOfAddress(session.scanner().hits(), healthAddress);
    const std::string frozen =
        session.execute("freeze " + std::to_string(healthIndex + 1) + " 777");
    check(contains(frozen, "frozen 0x"), "freeze reports the address: " + frozen);
    check(session.freezer().running(), "freezer thread runs");
    ask(&child, "damage");
#ifndef _WIN32
    usleep(120000);
#else
    Sleep(120);
#endif
    check(contains(ask(&child, "check"), "health 777"), "frozen value wins over the game");
    check(session.freezer().totalWrites() > 0, "freezer really wrote");
    check(contains(session.execute("frozen"), "= 777"), "frozen list shows the value");

    // --- watch mode: the list drops the address when the value changes ------
    check(session.execute("unfreeze all").find("released") != std::string::npos ||
              !session.freezer().running(),
          "freezer released before the watch test");
    session.execute("type i32");
    session.execute("scan 777");
    check(session.scanner().hits().size() >= 1, "value is found again for watching");
    check(session.execute("watch on").find("слежение") != std::string::npos, "watch turns on");
    check(session.watchEnabled(), "watch flag is on");
    std::string watchNote;
    const std::size_t beforeTick = session.tickWatch(&watchNote);
    check(beforeTick == session.scanner().hits().size(), "watch keeps the value while it matches");
    ask(&child, "damage");  // the game changes 777 -> 1
    session.tickWatch(&watchNote);
    check(session.scanner().hits().empty(),
          "watch drops the address once the number is not the one we searched: " + watchNote);
    check(!session.watchEnabled(), "watch switches itself off when nothing is left");
    session.execute("type i32");
    session.execute("scan 1");
    check(session.regionOfHit(0) != "", "the region of the selected address is known: " +
                                            session.regionOfHit(0));

    // --- unfreeze ----------------------------------------------------------
    session.execute("unfreeze all");
    check(!session.freezer().running(), "freezer stops when empty");
    ask(&child, "damage");
    check(contains(ask(&child, "check"), "health 1"), "unfrozen value is the game's again");

    // --- float and 64 bit values ------------------------------------------
    session.execute("type f64");
    const std::string floats = session.execute("scan 1234.5");
    check(session.scanner().hits().size() >= 1, "double scan finds the mana value: " + floats);
    bool manaWritten = false;
    for (std::size_t i = 0; i < session.scanner().hits().size() && !manaWritten; ++i) {
        session.execute("write " + std::to_string(i + 1) + " 7.25");
        if (contains(ask(&child, "check"), "mana 7.250")) manaWritten = true;
    }
    check(manaWritten, "a double is written correctly");

    session.execute("type i64");
    const std::string golds = session.execute("scan 1234567890123");
    check(session.scanner().hits().size() >= 1, "i64 scan finds the gold value: " + golds);
    bool goldWritten = false;
    for (std::size_t i = 0; i < session.scanner().hits().size() && !goldWritten; ++i) {
        session.execute("write " + std::to_string(i + 1) + " 5");
        if (contains(ask(&child, "check"), "gold 5 ")) goldWritten = true;
    }
    check(goldWritten, "a 64 bit value is written correctly");

    // --- unknown value snapshot + changed filter ---------------------------
    session.execute("type i32");
    const std::string snapshot = session.execute("scan any");
    check(session.scanner().hasSnapshot(),
          "snapshot of writable memory is taken: " + snapshot);
    ask(&child, "damage");  // health goes from 1 to 1 -> use a counter instead
    ask(&child, "increment");
    const std::string changed = session.execute("next chg");
    check(session.scanner().hits().size() > 0, "next chg keeps changed values: " + changed);
    check(!session.scanner().hasSnapshot(), "snapshot is released after the filter");

    // --- results / scrollback ---------------------------------------------
    // (health was damaged above, so re-scan for whatever it is now is out of
    //  scope; just make sure the results command renders addresses)
    session.execute("scan 1");
    check(contains(session.execute("results 3"), "0x"), "results render addresses");
    check(session.execute("write 999 1").rfind("error:", 0) == 0, "out of range index refused");
    check(session.execute("close").find("detached") != std::string::npos, "detach works");
    check(!session.target().isOpen(), "target closed");

    stopChild(&child);
}
#endif

}  // namespace

int main(int argc, char** argv) {
    std::printf("guardian tests\n");
    testValues();
    testSessionBasics();
    testUiModel();
#ifndef _WIN32
    if (argc > 1) {
        testAgainstProcess(argv[1]);
    } else {
        std::printf("no helper path given, skipping the end-to-end test\n");
    }
#endif
    std::printf("\n%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
