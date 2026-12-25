// SPDX-License-Identifier: MIT - Obsidian Core Studio, see LICENSE
// Host test for the AI edit guards (ai_guards.hpp).
//
// Regression for "добавил поезд, попросил скрипт - всё вернулось назад": an answer may only
// delete parts the user explicitly asked to delete, and an answer that would drop most of the
// scene has to be rejected in favour of the snapshot.
#include <cstdio>
#include <string>

#include "ai_guards.hpp"

static int failures = 0;

static void check(bool ok, const std::string &what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what.c_str());
        ++failures;
    }
}

int main() {
    // Normal requests must not allow deletes.
    const char *additive[] = {"add a train", "добавь поезд", "напиши скрипт для поезда",
                              "make it blue", "move the train 5 forward", "add a light"};
    for (const char *t : additive)
        check(!AiGuards::textAsksToDelete(t), std::string("treated as delete: ") + t);

    // Explicit removals must.
    const char *destructive[] = {"delete the train", "remove all walls", "убери поезд",
                                 "удали старые детали", "очисти сцену", "сотри куб"};
    for (const char *t : destructive)
        check(AiGuards::textAsksToDelete(t), std::string("missed delete intent: ") + t);

    // Scene collapse detection.
    check(!AiGuards::dropsTooMuch(0, 0), "empty scene flagged");
    check(!AiGuards::dropsTooMuch(4, 0), "tiny scene flagged");
    check(!AiGuards::dropsTooMuch(100, 85), "15% loss flagged");
    check(!AiGuards::dropsTooMuch(100, 100), "no change flagged");
    check(AiGuards::dropsTooMuch(100, 40), "60% loss not flagged");
    check(AiGuards::dropsTooMuch(20, 0), "full wipe not flagged");

    if (failures) {
        std::printf("%d ai guard test(s) failed\n", failures);
        return 1;
    }
    std::printf("ai guard tests ok\n");
    return 0;
}
