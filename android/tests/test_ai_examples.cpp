// Host test: the code we show the model must be valid for the engine, otherwise we teach it
// the wrong syntax (the model copies the worked example verbatim).
#include <cstdio>
#include <string>
#include "ai_examples.hpp"
#include "obsidian_core.h"
#include "studio_scene.hpp"

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

int main() {
    char *err = nullptr;
    int ok = obsidian_check(AiExamples::kScript, "scripts/example.lua", &err);
    if (!ok) {
        std::printf("example script does not compile: %s\n", err ? err : "syntax error");
        ++failures;
    }
    if (err) obsidian_free(err);

    JsonVal j = MiniJson::parse(AiExamples::kActions);
    CHECK(j.type == JsonVal::J_OBJ);
    CHECK(!j.s("say", "").empty());
    const JsonVal *actions = j.get("actions");
    CHECK(actions && actions->type == JsonVal::J_ARR);
    if (actions && actions->type == JsonVal::J_ARR) {
        CHECK(actions->arr.size() >= 3);
        bool sawScript = false;
        bool sawAnim = false;
        for (const auto &a : actions->arr) {
            std::string op = a.s("op", "");
            CHECK(!op.empty());
            if (op == "script") {
                sawScript = true;
                char *e = nullptr;
                int scriptOk = obsidian_check(a.s("content", "").c_str(), "example.lua", &e);
                if (!scriptOk) {
                    std::printf("inline example script: %s\n", e ? e : "syntax error");
                    ++failures;
                }
                if (e) obsidian_free(e);
            }
            if (op == "anim") {
                sawAnim = true;
                const JsonVal *tracks = a.get("tracks");
                CHECK(tracks && tracks->type == JsonVal::J_ARR && !tracks->arr.empty());
            }
        }
        CHECK(sawScript);
        CHECK(sawAnim);
    }
    if (failures == 0) std::printf("ai example tests ok\n");
    return failures == 0 ? 0 : 1;
}
