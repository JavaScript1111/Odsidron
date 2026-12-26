// Scripting language mode and the checks that go with it.
//
// The engine has one language with two dialects:
//
//   Obsidronium ("our Lua") - Lua syntax plus the shortcuts the editor teaches: indentation
//   blocks, "func name(args):", typed declarations (float/int/str/bool). It is compiled by the
//   C runtime straight to native code, there is no garbage collector and no Lua VM involved.
//
//   Lua - the same engine in strict classic mode: "function name(args) ... end", "local",
//   "then"/"do"/"end", no type words, no indentation-only blocks. Same runtime, same speed, but
//   a file written for plain Lua reads the way it always did.
//
// Both modes share one trap that this file also checks: a typed declaration at the top of a file
// ("float speed = 3") is local to THAT FILE, while a plain assignment ("speed = 3") is a global
// that every other script sees. Splitting a game into modules means module state has to be the
// second kind - the 2.6.0 starter project got this wrong and every frame raised "number expected".
#ifndef OBSIDIAN_STUDIO_LANG_HPP
#define OBSIDIAN_STUDIO_LANG_HPP

#include <cctype>
#include <string>
#include <vector>

namespace StudioLang {

enum Lang { OBSIDRONIUM = 0, LUA = 1 };

struct Issue {
    int line = 0;
    std::string text;
};

inline const char *name(int lang) { return lang == LUA ? "Lua" : "Obsidronium"; }

inline const char *shortName(int lang) { return lang == LUA ? "Lua" : "Our Lua"; }

inline const char *extension(int lang) { return lang == LUA ? ".lua" : ".obs"; }

// One line for the Settings button, so the choice explains itself.
inline const char *describe(int lang) {
    return lang == LUA
        ? "classic Lua syntax: function/end, local, no typed vars"
        : "our Lua: same syntax, C runtime, no GC, compiled to native code";
}

static const char *const kTypeWords[] = {"float", "int", "bool", "str"};

inline bool startsWith(const std::string &s, const char *prefix, size_t *len = nullptr) {
    size_t n = std::char_traits<char>::length(prefix);
    if (s.size() < n || s.compare(0, n, prefix) != 0) return false;
    if (len) *len = n;
    return true;
}

inline bool isNameChar(char c) { return std::isalnum((unsigned char)c) || c == '_'; }

// True when the line is a typed declaration such as "float vy = 0.0" at the start of the line.
// indentedOnly = false means "any indentation", true means "only unindented lines".
inline bool typedDeclaration(const std::string &line, std::string &varName, int &vtype, bool &indented) {
    size_t i = 0;
    indented = false;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) {
        indented = true;
        ++i;
    }
    for (const char *word : kTypeWords) {
        size_t n = std::char_traits<char>::length(word);
        if (line.compare(i, n, word) != 0) continue;
        size_t j = i + n;
        if (j >= line.size() || !std::isspace((unsigned char)line[j])) continue;
        while (j < line.size() && std::isspace((unsigned char)line[j])) ++j;
        size_t start = j;
        while (j < line.size() && isNameChar(line[j])) ++j;
        if (j == start) continue;
        varName = line.substr(start, j - start);
        vtype = 1;
        return true;
    }
    return false;
}

// Variables that look shared but are not: a typed declaration at the top of a file.
inline std::vector<Issue> fileLocalIssues(const std::string &src) {
    std::vector<Issue> out;
    int line = 0;
    size_t start = 0;
    while (start <= src.size()) {
        size_t end = src.find('\n', start);
        if (end == std::string::npos) end = src.size();
        std::string text = src.substr(start, end - start);
        ++line;
        std::string var;
        int vt = 0;
        bool indented = false;
        if (typedDeclaration(text, var, vt, indented) && !indented) {
            Issue is;
            is.line = line;
            is.text = "'" + var + "' is local to this file - write '" + var +
                      " = ...' (no type) to share it with other scripts";
            out.push_back(is);
        }
        if (end == src.size()) break;
        start = end + 1;
    }
    return out;
}

// Constructs that are not Lua: reported in Lua mode with the line to fix.
inline std::vector<Issue> luaOnlyIssues(const std::string &src) {
    std::vector<Issue> out;
    int line = 0;
    size_t start = 0;
    while (start <= src.size()) {
        size_t end = src.find('\n', start);
        if (end == std::string::npos) end = src.size();
        std::string text = src.substr(start, end - start);
        ++line;
        // strip a comment tail so "-- use func here" is not reported
        size_t dash = text.find("--");
        std::string code = dash == std::string::npos ? text : text.substr(0, dash);
        std::string trimmed;
        for (char c : text) if (!std::isspace((unsigned char)c)) trimmed += c;

        std::string var;
        int vt = 0;
        bool indented = false;
        if (typedDeclaration(code, var, vt, indented)) {
            Issue is;
            is.line = line;
            is.text = "Lua has no typed variables: write '" + var + " = ...' without the type word";
            out.push_back(is);
        } else if (startsWith(code, "func ") || startsWith(code, "func\t")) {
            Issue is;
            is.line = line;
            is.text = "'func' is Obsidronium: use 'function name(args)' in Lua mode";
            out.push_back(is);
        } else if (!code.empty() && code.back() == ':' &&
                   !startsWith(code, "function") && !startsWith(code, "else") &&
                   !startsWith(code, "if ") && text.find(':') != std::string::npos) {
            Issue is;
            is.line = line;
            is.text = "indentation block needs 'then'/'do' ... 'end' in Lua mode";
            out.push_back(is);
        } else if (startsWith(code, "elif ")) {
            Issue is;
            is.line = line;
            is.text = "'elif' is Obsidronium: use 'elseif' in Lua mode";
            out.push_back(is);
        }
        (void)trimmed;
        if (end == src.size()) break;
        start = end + 1;
    }
    return out;
}

// First blocking issue for the chosen language, as "line N: text" (empty when clean).
inline std::string firstBlockingIssue(int lang, const std::string &src) {
    if (lang != LUA) return std::string();
    std::vector<Issue> issues = luaOnlyIssues(src);
    if (issues.empty()) return std::string();
    return "line " + std::to_string(issues[0].line) + ": " + issues[0].text;
}

} // namespace StudioLang

#endif
