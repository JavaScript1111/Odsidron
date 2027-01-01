#include "guardian/session.h"

#include <algorithm>
#include <cctype>
#include <cinttypes>
#include <cstdlib>
#include <cstdio>
#include <sstream>

namespace guardian {
namespace {

std::string trim(const std::string& text) {
    std::size_t begin = text.find_first_not_of(" \t\r\n");
    if (begin == std::string::npos) return {};
    std::size_t end = text.find_last_not_of(" \t\r\n");
    return text.substr(begin, end - begin + 1);
}

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::vector<std::string> splitWords(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream stream(text);
    std::string word;
    while (stream >> word) out.push_back(word);
    return out;
}

bool parseUnsigned(const std::string& text, std::size_t* value) {
    if (text.empty()) return false;
    char* end = nullptr;
    unsigned long long parsed = std::strtoull(text.c_str(), &end, 10);
    if (end == text.c_str() || *end != '\0') return false;
    *value = static_cast<std::size_t>(parsed);
    return true;
}

}  // namespace

Session::Session() {
    scanner_.setType(ValueType::I32);
    freezer_.setTarget(&target_);
}

void Session::pushScrollback(const std::string& text) {
    if (text.empty()) return;
    std::size_t start = 0;
    while (start <= text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        scrollback_.push_back(text.substr(start, end - start));
        start = end + 1;
    }
    while (scrollback_.size() > kScrollbackLines) scrollback_.pop_front();
}

std::string Session::formatAddress(uintptr_t address) const {
    char text[32];
    std::snprintf(text, sizeof(text), "0x%" PRIxPTR, static_cast<uintptr_t>(address));
    return text;
}

std::string Session::formatHit(std::size_t index, uint64_t raw) const {
    return formatAddress(scanner_.hits()[index].address) + " = " +
           formatValue(scanner_.type(), raw);
}

bool Session::parseHitIndex(const std::string& text, std::size_t* index, std::string* error) const {
    std::size_t oneBased = 0;
    if (!parseUnsigned(text, &oneBased) || oneBased == 0) {
        *error = "index must be 1.." + std::to_string(scanner_.hits().size()) +
                 " (see the results command)";
        return false;
    }
    if (oneBased > scanner_.hits().size()) {
        *error = "index " + std::to_string(oneBased) + " is out of range, there are " +
                 std::to_string(scanner_.hits().size()) + " results";
        return false;
    }
    *index = oneBased - 1;
    return true;
}

std::string Session::execute(const std::string& line) {
    const std::string text = trim(line);
    pushScrollback("> " + text);
    if (text.empty()) return "";
    const std::vector<std::string> words = splitWords(text);
    const std::string command = lower(words.front());
    const std::string argument = trim(text.substr(words.front().size()));

    std::string output;
    if (command == "help" || command == "?" || command == "h") {
        output = commandHelp();
    } else if (command == "list" || command == "ps") {
        output = commandList(argument);
    } else if (command == "open" || command == "attach") {
        output = commandOpen(argument);
    } else if (command == "close" || command == "detach") {
        if (!target_.isOpen()) {
            output = "error: nothing is attached";
        } else {
            freezer_.stop();
            freezer_.clear();
            scanner_.clear();
            watch_ = false;
            lastScanValue_.clear();
            const std::string name = target_.name();
            target_.close();
            output = "detached from " + name;
        }
    } else if (command == "type") {
        output = commandType(argument);
    } else if (command == "scan" || command == "first") {
        output = commandScan(argument);
    } else if (command == "next" || command == "filter") {
        output = commandNext(argument);
    } else if (command == "results" || command == "list-hits") {
        output = commandResults(argument);
    } else if (command == "write" || command == "set") {
        output = commandWrite(argument);
    } else if (command == "freeze" || command == "lock") {
        output = commandFreeze(argument);
    } else if (command == "unfreeze" || command == "unlock") {
        output = commandUnfreeze(argument);
    } else if (command == "frozen") {
        output = commandFrozen();
    } else if (command == "clear") {
        scanner_.clear();
        watch_ = false;
        lastScanValue_.clear();
        output = "results cleared";
    } else if (command == "watch") {
        const std::string what = lower(argument);
        if (what == "on" || what == "1" || what.empty()) {
            if (!scanner_.hasResults()) {
                output = "error: run scan first, there is nothing to watch";
            } else {
                watch_ = true;
                output = "слежение включено: остаются только адреса со значением " + lastScanValue_;
            }
        } else {
            watch_ = false;
            output = "слежение выключено";
        }
    } else if (command == "status") {
        output = statusLine();
    } else if (command == "quit" || command == "exit") {
        wantsQuit_ = true;
        output = "[quit]";
    } else {
        output = "error: unknown command '" + words.front() + "', type help";
    }
    pushScrollback(output);
    return output;
}

std::string Session::statusLine() const {
    std::string line;
    if (target_.isOpen()) {
        line = "pid " + std::to_string(target_.pid()) + " (" + target_.name() + ")";
    } else {
        line = "no process attached (list, then open <pid|name>)";
    }
    line += " | " + std::string(valueName(scanner_.type()));
    if (scanner_.hasSnapshot()) {
        line += " | snapshot " + std::to_string(scanner_.snapshotBytes() / (1024 * 1024)) + " MB";
    }
    if (watch_) line += " | слежение";
    if (scanner_.hasResults()) {
        line += " | " + std::to_string(scanner_.hits().size()) + " hits";
        if (scanner_.truncated()) line += " (capped)";
    }
    const std::size_t frozen = freezer_.size();
    if (frozen > 0) {
        line += " | frozen " + std::to_string(frozen);
    }
    return line;
}

std::string Session::commandHelp() const {
    return "commands:\n"
           "  list [text]        - processes this user can attach to\n"
           "  open <pid|name>    - attach to a game\n"
           "  close              - detach and clear everything\n"
           "  type <t>           - i8 u8 i16 u16 i32 u32 i64 u64 f32 f64 (f32 for health bars)\n"
           "  scan <value>       - first search for an exact value\n"
           "  scan any           - first search when the value is unknown\n"
           "  next <filter> [v]  - narrow down: eq ne gt lt inc dec chg unc\n"
           "  results [n]        - show results (default 20)\n"
           "  write <n> <value>  - write a value once\n"
           "  freeze <n> <value> - keep writing it (real time edit)\n"
           "  unfreeze <n|all>   - stop keeping it\n"
           "  frozen             - list frozen values\n"
           "  status, clear, help, quit\n"
           "example: type i32 / scan 100 / next dec / results / freeze 1 99999";
}

std::string Session::commandList(const std::string& filter) const {
    std::string error;
    std::vector<ProcessEntry> processes = Target::list(&error);
    if (processes.empty()) return "error: no processes visible" + (error.empty() ? "" : ": " + error);
    std::string out;
    std::size_t shown = 0;
    for (const ProcessEntry& entry : processes) {
        if (!filter.empty()) {
            std::string haystack = lower(entry.name);
            if (haystack.find(lower(filter)) == std::string::npos) continue;
        }
        if (shown >= 100) {
            out += "... (more, narrow it down with list <text>)\n";
            break;
        }
        out += std::to_string(entry.pid) + "  " + entry.name + "\n";
        ++shown;
    }
    if (shown == 0) {
        return "error: nothing matched '" + filter + "'";
    }
    return trim(out);
}

std::string Session::commandOpen(const std::string& argument) {
    if (argument.empty()) return "error: open <pid|name>";
    std::string error;
    std::size_t pid = 0;
    if (parseUnsigned(argument, &pid) && pid > 0) {
        if (!target_.open(static_cast<uint32_t>(pid), &error)) {
            return "error: " + error;
        }
    } else {
        std::vector<ProcessEntry> matches;
        if (!Target::findByName(argument, &matches, &error)) {
            return "error: no process with '" + argument + "' in its name";
        }
        if (matches.size() > 1) {
            std::string out = "several processes match, open one by pid:\n";
            for (const ProcessEntry& entry : matches) {
                out += std::to_string(entry.pid) + "  " + entry.name + "\n";
            }
            return trim(out);
        }
        if (!target_.open(matches.front().pid, &error)) {
            return "error: " + error;
        }
    }
    freezer_.stop();
    freezer_.clear();
    scanner_.clear();
    watch_ = false;
    lastScanValue_.clear();
    return "attached to pid " + std::to_string(target_.pid()) + " (" + target_.name() +
           "); value type is " + valueName(scanner_.type());
}

std::string Session::commandType(const std::string& argument) {
    if (argument.empty()) return std::string("value type: ") + valueName(scanner_.type());
    ValueType type = ValueType::I32;
    if (!valueTypeFromName(argument, &type)) {
        return "error: unknown type '" + argument + "', use i8 u8 i16 u16 i32 u32 i64 u64 f32 f64";
    }
    scanner_.setType(type);
    return std::string("value type: ") + valueName(type);
}

std::string Session::commandScan(const std::string& argument) {
    if (!target_.isOpen()) return "error: attach to a process first (open <pid|name>)";
    if (argument.empty()) return "error: scan <value> or scan any";
    std::string error;
    const std::string what = lower(argument);
    bool ok = false;
    if (what == "any" || what == "unknown" || what == "?") {
        ok = scanner_.scanSnapshot(target_, &error);
    } else {
        ok = scanner_.scanExact(target_, argument, &error);
    }
    if (!ok) return "error: " + error;
    if (!scanner_.hasSnapshot() && !scanner_.hasResults()) {
        watch_ = false;
    }
    if (scanner_.hasResults() && what != "any" && what != "unknown" && what != "?") {
        lastScanValue_ = argument;
        watch_ = false;
    }
    if (scanner_.hasSnapshot() && !scanner_.hasResults()) {
        return "snapshot of " + std::to_string(scanner_.snapshotBytes() / (1024 * 1024)) +
               " MB taken; now change the value in the game and run next chg (or inc/dec/unc)";
    }
    std::string out = std::to_string(scanner_.hits().size()) + " addresses";
    if (scanner_.truncated()) out += " (capped, narrow the search)";
    if (scanner_.hits().empty()) out = "nothing found; try another value type (type f32)";
    return out;
}

std::string Session::commandNext(const std::string& argument) {
    if (!target_.isOpen()) return "error: attach to a process first (open <pid|name>)";
    if (!scanner_.hasSession()) return "error: run scan first";
    const std::vector<std::string> words = splitWords(argument);
    if (words.empty()) {
        return "error: next <eq|ne|gt|lt|inc|dec|chg|unc> [value]";
    }
    FilterKind kind = FilterKind::Changed;
    if (!filterFromName(words.front(), &kind)) {
        return "error: unknown filter '" + words.front() + "', use eq ne gt lt inc dec chg unc";
    }
    std::string value;
    if (words.size() > 1) {
        value = argument.substr(argument.find(words[1]));
    }
    std::string error;
    if (!scanner_.nextScan(target_, kind, value, &error)) {
        return "error: " + error;
    }
    std::string out = std::to_string(scanner_.hits().size()) + " addresses left";
    if (scanner_.hits().empty()) out = "no addresses left, start over with scan";
    return out;
}

std::string Session::commandResults(const std::string& argument) const {
    if (!scanner_.hasResults()) return "error: no results yet (scan <value>)";
    std::size_t limit = 20;
    if (!argument.empty()) parseUnsigned(argument, &limit);
    if (limit == 0) limit = 20;
    std::string out;
    const std::size_t count = std::min(limit, scanner_.hits().size());
    for (std::size_t i = 0; i < count; ++i) {
        out += std::to_string(i + 1) + ". " + formatHit(i, scanner_.hits()[i].raw) + "\n";
    }
    if (scanner_.hits().size() > count) {
        out += "... " + std::to_string(scanner_.hits().size() - count) + " more\n";
    }
    return trim(out);
}

std::string Session::commandWrite(const std::string& argument) {
    if (!target_.isOpen()) return "error: attach to a process first (open <pid|name>)";
    const std::vector<std::string> words = splitWords(argument);
    if (words.size() < 2) return "error: write <n> <value>";
    std::size_t index = 0;
    std::string error;
    if (!parseHitIndex(words[0], &index, &error)) return "error: " + error;
    uint64_t raw = 0;
    if (!parseValue(scanner_.type(), words[1], &raw)) {
        return std::string("error: cannot read '") + words[1] + "' as " + valueName(scanner_.type());
    }
    const Hit& hit = scanner_.hits()[index];
    if (!target_.write(hit.address, &raw, valueSize(scanner_.type()))) {
        return "error: the process refused the write";
    }
    return "wrote " + formatValue(scanner_.type(), raw) + " to " + formatAddress(hit.address);
}

std::string Session::commandFreeze(const std::string& argument) {
    if (!target_.isOpen()) return "error: attach to a process first (open <pid|name>)";
    const std::vector<std::string> words = splitWords(argument);
    if (words.size() < 2) return "error: freeze <n> <value>";
    std::size_t index = 0;
    std::string error;
    if (!parseHitIndex(words[0], &index, &error)) return "error: " + error;
    uint64_t raw = 0;
    if (!parseValue(scanner_.type(), words[1], &raw)) {
        return std::string("error: cannot read '") + words[1] + "' as " + valueName(scanner_.type());
    }
    freezer_.add(scanner_.hits()[index].address, scanner_.type(), raw);
    freezer_.writeOnce();
    if (!freezer_.running()) freezer_.start(20);
    return "frozen " + formatAddress(scanner_.hits()[index].address) + " at " +
           formatValue(scanner_.type(), raw) + " (rewritten every 20 ms)";
}

std::string Session::commandUnfreeze(const std::string& argument) {
    if (freezer_.size() == 0) return "nothing is frozen";
    if (lower(argument) == "all") {
        freezer_.clear();
        freezer_.stop();
        return "all frozen values released";
    }
    std::size_t index = 0;
    if (!parseUnsigned(argument, &index) || index == 0 || index > freezer_.size()) {
        return "error: unfreeze <n|all>, see frozen";
    }
    freezer_.remove(index - 1);
    if (freezer_.size() == 0) freezer_.stop();
    return "released frozen #" + std::to_string(index);
}

bool Session::canTickWatch() const {
    if (!watch_ || lastScanValue_.empty() || !target_.isOpen()) return false;
    return scanner_.hasResults();
}

std::size_t Session::tickWatch(std::string* note) {
    if (!canTickWatch()) return scanner_.hits().size();
    // Very large result lists would be scanned on every tick; the player is
    // asked to narrow the search instead.
    if (scanner_.hits().size() > 40000) {
        if (note) *note = "слишком много результатов для слежения - сузь поиск";
        return scanner_.hits().size();
    }
    std::string error;
    const std::size_t before = scanner_.hits().size();
    scanner_.nextScan(target_, FilterKind::Equal, lastScanValue_, &error);
    const std::size_t left = scanner_.hits().size();
    if (note) {
        if (left == 0) {
            *note = "значение изменилось: ни один адрес больше не равен " + lastScanValue_;
        } else if (left < before) {
            *note = "слежение: выпало " + std::to_string(before - left) + ", осталось " +
                    std::to_string(left);
        } else {
            *note = "слежение: осталось " + std::to_string(left);
        }
    }
    if (left == 0) watch_ = false;
    return left;
}

std::string Session::regionOfHit(std::size_t index) const {
    if (index >= scanner_.hits().size()) return {};
    return target_.describeAddress(scanner_.hits()[index].address);
}

std::string Session::commandFrozen() const {
    const std::vector<FrozenValue> values = freezer_.entries();
    if (values.empty()) return "nothing is frozen";
    std::string out;
    for (std::size_t i = 0; i < values.size(); ++i) {
        out += std::to_string(i + 1) + ". " + formatAddress(values[i].address) + " = " +
               formatValue(values[i].type, values[i].raw) + "\n";
    }
    return trim(out);
}

}  // namespace guardian
