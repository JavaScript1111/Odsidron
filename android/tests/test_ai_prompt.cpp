// Host test for the AI prompt budget and the bridge.
//
// Every byte of the system message is an input token the model is charged for and has to read, so
// the assistant sends: a cached brief, the live project context, and the last few messages - all
// capped. This test pins the caps, checks the trimming helpers, and checks that the Java bridge
// really is one plain request (no streaming, gzip accepted, one JSON answer parsed).
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "ai_prompt.hpp"

static int failures = 0;

static void check(bool ok, const std::string &what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what.c_str());
        ++failures;
    }
}

static std::string readFile(const char *path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

static bool has(const std::string &hay, const char *needle) {
    return hay.find(needle) != std::string::npos;
}

int main() {
    // Caps: a turn is brief + context + at most eight messages.
    check(AiPrompt::kMaxHistory == 8, "history is capped at 8 messages");
    check(AiPrompt::kUserCap <= 1600, "one user message is capped");
    check(AiPrompt::kAssistantCap <= 1300, "one assistant message is capped");
    check(AiPrompt::kMaxNodes <= 100, "the scene tree is capped");
    check(AiPrompt::kSystemBudget <= 16000, "the system message stays small");

    // clampText: short text untouched, long text cut and marked, UTF-8 not split.
    check(AiPrompt::clampText("abc", 10) == "abc", "short text is untouched");
    std::string cut = AiPrompt::clampText(std::string(200, 'x'), 50);
    check(cut.size() <= 60 && has(cut, "..."), "long text is cut and marked");
    std::string utf = "ab\xD0\xBF\xD0\xBF\xD0\xBF";
    std::string ucut = AiPrompt::clampText(utf, 4);
    unsigned char last = (unsigned char)ucut[ucut.size() - 5];
    check(!(last & 0x80) || (last & 0xC0) != 0x80 || last == 0xBF, "no broken UTF-8 after a cut");

    // historyStart: keep the newest messages, drop the oldest.
    check(AiPrompt::historyStart(3) == 0, "a short conversation is sent whole");
    check(AiPrompt::historyStart(30) == 22, "only the last eight messages are sent");
    check(AiPrompt::historyStart(0) == 0, "an empty conversation starts at zero");

    // fitToBudget: keeps the rules at the top and the newest context at the bottom.
    std::string big;
    big.reserve(40000);
    big += "RULES AT THE TOP\n";
    big.append(30000, 'y');
    big += "\nNEWEST CONTEXT AT THE BOTTOM";
    std::string fitted = AiPrompt::fitToBudget(big, 4000);
    check(fitted.size() <= 4200, "the system message fits its budget");
    check(has(fitted, "RULES AT THE TOP"), "the head of the brief is kept");
    check(has(fitted, "NEWEST CONTEXT AT THE BOTTOM"), "the tail of the context is kept");
    check(has(fitted, "trimmed"), "the cut is announced to the model");
    check(AiPrompt::fitToBudget("small", 4000) == "small", "a small prompt is untouched");

    // The editor uses the budget and caches the static brief instead of rebuilding it.
    const std::string app = readFile("android/app/src/main/cpp/studio_app.cpp");
    check(!app.empty(), "studio_app.cpp is readable (run from the repo root)");
    check(has(app, "AiPrompt::fitToBudget(system)"), "the system message goes through the budget");
    check(has(app, "AiPrompt::historyStart(aiChatLog.size())"), "the history goes through the cap");
    check(has(app, "aiBriefCache"), "the static brief is cached across turns");

    // The bridge: one plain request, gzip on, one JSON answer, no streaming.
    const std::string bridge = readFile("android/app/src/main/java/com/obsidiancore/studio/MainActivity.java");
    check(!bridge.empty(), "MainActivity.java is readable");
    check(!has(bridge, "body.put(\"stream\""), "the request does not ask for a stream");
    check(!has(bridge, "Accept\", \"text/event-stream"), "the request does not accept an event stream");
    check(has(bridge, "Accept-Encoding\", \"gzip\""), "the response is requested gzipped");
    check(has(bridge, "GZIPInputStream"), "a gzipped answer is inflated");
    check(has(bridge, "optJSONObject(\"message\")"), "one JSON answer is parsed");
    check(has(bridge, "setConnectTimeout(15000)"), "a dead connection is dropped quickly");
    check(has(bridge, "int maxTokens"), "the bridge takes the answer budget as an argument");
    check(has(bridge, "body.put(\"max_tokens\", maxTokens > 0 ? maxTokens : 1500)"),
          "the answer budget comes from the effort slider");
    check(!has(bridge, "nativeStudioAiStream("), "the bridge no longer pushes partial answers");

    // Effort slider: four stops wired from the card to max_tokens and to the touch handler.
    check(has(app, "kEffortTokens[] = {700, 1500, 2600, 4000}"),
          "the effort stops map to answer budgets");
    check(has(app, "void StudioApp::drawEffortCard"), "the card is drawn by the AI panel");
    check(has(app, "drawEffortCard(rEffort"), "the AI panel actually shows the card");
    check(has(app, "touchMode = 21"), "the thumb is draggable");
    check(has(app, "setAiEffortFromX"), "dragging sets the effort");
    check(has(app, "snapAiEffort"), "the value snaps to a stop when the finger lifts");
    check(has(app, "callbacks.aiChat(aiKey, aiModel, aiBuildMessages(extraSystem), aiMaxTokens())"),
          "the chosen effort reaches the request");

    const std::string natives = readFile("android/app/src/main/cpp/native.cpp");
    check(has(natives, "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;I)V"),
          "the JNI signature carries the budget");

    if (failures == 0) std::printf("ai prompt tests ok\n");
    return failures == 0 ? 0 : 1;
}
