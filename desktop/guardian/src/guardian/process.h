#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace guardian {

struct ProcessEntry {
    uint32_t pid = 0;
    std::string name;
};

struct MemoryRegion {
    uintptr_t base = 0;
    std::size_t size = 0;
    std::string path;
};

// Attaches to another process on this machine (same user) and reads/writes its
// memory. Linux goes through process_vm_* with a /proc/<pid>/mem fallback,
// Windows through ReadProcessMemory/WriteProcessMemory.
class Target {
public:
    Target() = default;
    ~Target();

    Target(const Target&) = delete;
    Target& operator=(const Target&) = delete;

    // All processes the current user can see.
    static std::vector<ProcessEntry> list(std::string* error);

    // Case-insensitive substring match on the process name.
    static bool findByName(const std::string& name, std::vector<ProcessEntry>* matches,
                           std::string* error);

    bool open(uint32_t pid, std::string* error);
    void close();
    bool isOpen() const { return open_; }
    uint32_t pid() const { return pid_; }
    const std::string& name() const { return name_; }
    bool alive() const;

    // Writable, readable private mappings - what a game's variables live in.
    bool regions(std::vector<MemoryRegion>* out, std::string* error) const;

    // "game.exe+0x1a20" / "[heap]" / "[stack]" / "private 0x..." - helps to
    // see what kind of variable an address belongs to.
    std::string describeAddress(uintptr_t address) const;

    bool read(uintptr_t address, void* buffer, std::size_t size) const;
    bool write(uintptr_t address, const void* buffer, std::size_t size) const;

private:
    bool open_ = false;
    uint32_t pid_ = 0;
    std::string name_;
#ifdef _WIN32
    void* handle_ = nullptr;
#else
    int fd_ = -1;
#endif
};

}  // namespace guardian
