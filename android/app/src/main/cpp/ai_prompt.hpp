// Prompt budget for the AI assistant.
//
// The assistant used to send the whole brief, the whole scene, every script it could find and the
// last twenty chat messages on every turn. Most of that is repeated text the model already has,
// and it arrives as input tokens: slower, costlier and no smarter. Everything here is a hard cap
// so a turn stays small and a reply comes back in seconds:
//
//   system message  = brief (cached) + live project context, capped to kSystemBudget bytes
//   history         = the last kMaxHistory messages, each capped
//   sources         = main.obs plus kMaxScriptSources scripts, capped
//
// The numbers are deliberately not configurable in the UI: one answer should look the same today
// as tomorrow, and a test (android/tests/test_ai_prompt.cpp) pins them.
#ifndef OBSIDIAN_AI_PROMPT_HPP
#define OBSIDIAN_AI_PROMPT_HPP

#include <string>

namespace AiPrompt {

constexpr int kMaxHistory = 8;         // messages kept from the conversation
constexpr int kUserCap = 1500;         // bytes of one user message
constexpr int kAssistantCap = 1200;    // bytes of one assistant message
constexpr int kMaxNodes = 80;          // scene tree lines in the project context
constexpr int kMainSourceCap = 1200;   // bytes of main.obs shown to the model
constexpr int kScriptSourceCap = 900;  // bytes of one extra script
constexpr int kMaxScriptSources = 2;   // extra scripts shown
constexpr size_t kSystemBudget = 14000;

// Cut a string to `cap` bytes and mark the cut, so the model knows it is not seeing everything.
inline std::string clampText(const std::string &s, size_t cap) {
    if (s.size() <= cap) return s;
    std::string out = s.substr(0, cap);
    // do not split a UTF-8 sequence
    while (!out.empty() && ((unsigned char)out.back() & 0xC0) == 0x80) out.pop_back();
    out += "\n...";
    return out;
}

// Index of the first message to send when only the last `maxHistory` are kept.
inline size_t historyStart(size_t total, int maxHistory = kMaxHistory) {
    if (maxHistory <= 0) return total;
    return total > (size_t)maxHistory ? total - (size_t)maxHistory : 0;
}

// Keep the head (the rules) and the tail (the newest context), drop the middle when over budget.
inline std::string fitToBudget(const std::string &s, size_t budget = kSystemBudget) {
    if (s.size() <= budget) return s;
    size_t head = budget / 3;
    size_t tail = budget - head - 24;
    return s.substr(0, head) + "\n... (project context trimmed)\n" +
           s.substr(s.size() - tail);
}

} // namespace AiPrompt

#endif
