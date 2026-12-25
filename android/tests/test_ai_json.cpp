// Host test for the JSON the AI chat builds. Regression guard: MiniJson::esc already
// returns a quoted string, so composing "...content\":\"" + esc(x) + "\"" produces an empty
// string followed by garbage and org.json rejects the whole request ("Unterminated object").
#include <cstdio>
#include <string>
#include "studio_scene.hpp"

static int failures = 0;
#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            ++failures;                                                   \
        }                                                                 \
    } while (0)

static std::string chatMessages(const std::string &system, const std::string &user) {
    std::string json = "[{\"role\":\"system\",\"content\":" + MiniJson::esc(system) + "}";
    json += ",{\"role\":\"user\",\"content\":" + MiniJson::esc(user) + "}]";
    return json;
}

static std::string chatLogFile(const std::string &userText, const std::string &aiText) {
    std::string json = "[\n  {\"role\":\"user\",\"text\":" + MiniJson::esc(userText) + "},\n";
    json += "  {\"role\":\"assistant\",\"text\":" + MiniJson::esc(aiText) + "}\n]\n";
    return json;
}

int main() {
    const std::string system =
        "YOU ARE THE BUILT-IN AI OF \"OBSIDIAN CORE STUDIO\" (Android 3D engine)\n"
        "second line with\ttab and \\ backslash\nКириллица: привет, \"ёлочки\" и - дефис\n";
    const std::string user = "привет \"кто\" ты?\n2\\3 <tag> & {json}";

    std::string messages = chatMessages(system, user);
    // No unescaped double quotes may appear right after the content colon.
    CHECK(messages.find("\"content\":\"\"") == std::string::npos);
    JsonVal parsed = MiniJson::parse(messages);
    CHECK(parsed.type == JsonVal::J_ARR);
    CHECK(parsed.arr.size() == 2);
    CHECK(parsed.arr[0].s("role", "") == "system");
    CHECK(parsed.arr[0].s("content", "") == system);
    CHECK(parsed.arr[1].s("role", "") == "user");
    CHECK(parsed.arr[1].s("content", "") == user);

    std::string log = chatLogFile(user, system);
    JsonVal logParsed = MiniJson::parse(log);
    CHECK(logParsed.type == JsonVal::J_ARR);
    CHECK(logParsed.arr.size() == 2);
    CHECK(logParsed.arr[0].s("role", "") == "user");
    CHECK(logParsed.arr[0].s("text", "") == user);
    CHECK(logParsed.arr[1].s("role", "") == "assistant");
    CHECK(logParsed.arr[1].s("text", "") == system);

    // Escaped control characters must survive the round trip too (scripts contain tabs).
    const std::string script = "func f(int a):\n\tprint(\"x\\n\")\n";
    JsonVal s = MiniJson::parse("[{\"content\":" + MiniJson::esc(script) + "}]");
    CHECK(s.type == JsonVal::J_ARR);
    CHECK(s.arr[0].s("content", "") == script);

    if (failures == 0) std::printf("ai json tests ok\n");
    return failures == 0 ? 0 : 1;
}
