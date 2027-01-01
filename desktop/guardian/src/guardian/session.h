#pragma once

#include <cstddef>
#include <deque>
#include <string>
#include <vector>

#include "guardian/freezer.h"
#include "guardian/process.h"
#include "guardian/scanner.h"
#include "guardian/value.h"

namespace guardian {

// Everything the overlay and the CLI do runs through here, so both front ends
// behave exactly the same and the tests can drive the real command pipeline.
class Session {
public:
    Session();

    // Executes one command line and returns the text to show. "quit" and "exit"
    // return the marker "[quit]" so the caller can shut down.
    std::string execute(const std::string& line);

    bool wantsQuit() const { return wantsQuit_; }

    Target& target() { return target_; }
    const Target& target() const { return target_; }
    Scanner& scanner() { return scanner_; }
    const Scanner& scanner() const { return scanner_; }
    Freezer& freezer() { return freezer_; }
    const Freezer& freezer() const { return freezer_; }
    ValueType type() const { return scanner_.type(); }

    // One line for the overlay header.
    std::string statusLine() const;

    // "Слежение": keep only the addresses that still hold the number we
    // searched for. When the game changes the value, its address drops out of
    // the list on the next tick - which is exactly what tells the player that
    // this address was not the variable they are after.
    void setWatch(bool on) { watch_ = on; }
    bool watchEnabled() const { return watch_; }
    const std::string& lastScanValue() const { return lastScanValue_; }
    bool canTickWatch() const;
    // Re-checks the results against the searched number, returns how many are left.
    std::size_t tickWatch(std::string* note);

    // Where the address lives: "game.exe", "[heap]", "[stack]", "[private]".
    std::string regionOfHit(std::size_t index) const;

    // Everything printed so far, newest last (capped).
    const std::deque<std::string>& scrollback() const { return scrollback_; }
    void pushScrollback(const std::string& text);

    static constexpr std::size_t kScrollbackLines = 400;

private:
    std::string commandHelp() const;
    std::string commandList(const std::string& filter) const;
    std::string commandOpen(const std::string& argument);
    std::string commandScan(const std::string& argument);
    std::string commandNext(const std::string& argument);
    std::string commandResults(const std::string& argument) const;
    std::string commandWrite(const std::string& argument);
    std::string commandFreeze(const std::string& argument);
    std::string commandUnfreeze(const std::string& argument);
    std::string commandFrozen() const;
    std::string commandType(const std::string& argument);

    bool parseHitIndex(const std::string& text, std::size_t* index, std::string* error) const;
    std::string formatHit(std::size_t index, uint64_t raw) const;
    std::string formatAddress(uintptr_t address) const;

    Target target_;
    Scanner scanner_;
    Freezer freezer_;
    std::deque<std::string> scrollback_;
    bool wantsQuit_ = false;
    bool watch_ = false;
    std::string lastScanValue_;
};

}  // namespace guardian
