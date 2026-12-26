// SPDX-License-Identifier: MIT - Obsidian Core Studio, see LICENSE
#pragma once
#include <cctype>
#include <string>

// Guards around AI-authored edits. Kept header-only and free of scene types so they can be tested
// on the host: both rules below exist because a model quietly deleted work it was not asked to
// touch ("добавил поезд, потом попросил скрипт - всё вернулось назад").
namespace AiGuards {

// True when the user explicitly asked for something to be removed. Only then may an answer delete
// parts that already existed before the turn.
inline bool textAsksToDelete(const std::string &text) {
    static const char *kWords[] = {"delete", "remove", "erase", "clear", "wipe", "drop",
                                   "удали", "удалить", "убери", "убрать", "сотри", "очист", "снеси"};
    std::string low;
    low.reserve(text.size());
    for (char ch : text) low.push_back((char)std::tolower((unsigned char)ch));
    for (const char *w : kWords) {
        if (low.find(w) != std::string::npos) return true;
    }
    return false;
}

// True when an answer would remove most of the scene. Used to restore the snapshot instead of
// silently accepting the loss: losing 20% of the parts without being asked is always a bug.
inline bool dropsTooMuch(int nodesBefore, int nodesAfter) {
    if (nodesBefore < 5) return false;
    return nodesAfter * 5 < nodesBefore * 4;
}

}  // namespace AiGuards
