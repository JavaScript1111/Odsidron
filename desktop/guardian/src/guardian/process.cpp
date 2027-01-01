#include "guardian/process.h"

#include <algorithm>
#include <cctype>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#else
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <sys/uio.h>
#include <unistd.h>
#endif

#ifdef _WIN32
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif

namespace guardian {
namespace {

bool containsIgnoreCase(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) return true;
    if (needle.size() > haystack.size()) return false;
    for (std::size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
        bool same = true;
        for (std::size_t j = 0; j < needle.size(); ++j) {
            if (std::tolower(static_cast<unsigned char>(haystack[i + j])) !=
                std::tolower(static_cast<unsigned char>(needle[j]))) {
                same = false;
                break;
            }
        }
        if (same) return true;
    }
    return false;
}

}  // namespace

#ifdef _WIN32
namespace {

std::string baseName(std::string path) {
    std::size_t slash = path.find_last_of("\\/");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

bool accessible(DWORD pid) {
    HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!handle) return false;
    CloseHandle(handle);
    return true;
}

}  // namespace

std::vector<ProcessEntry> Target::list(std::string* error) {
    std::vector<ProcessEntry> out;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        if (error) *error = "CreateToolhelp32Snapshot failed";
        return out;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (entry.th32ProcessID == 0) continue;
            if (!accessible(entry.th32ProcessID)) continue;
            char name[512] = {0};
            WideCharToMultiByte(CP_UTF8, 0, entry.szExeFile, -1, name, sizeof(name) - 1, nullptr,
                                nullptr);
            out.push_back({static_cast<uint32_t>(entry.th32ProcessID), name});
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    std::sort(out.begin(), out.end(), [](const ProcessEntry& a, const ProcessEntry& b) {
        return strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    return out;
}

Target::~Target() { close(); }

bool Target::open(uint32_t pid, std::string* error) {
    close();
    HANDLE handle = OpenProcess(PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION |
                                    PROCESS_QUERY_INFORMATION,
                                FALSE, pid);
    if (!handle) {
        if (error) {
            *error = "OpenProcess failed (" + std::to_string(GetLastError()) +
                     "), run the tool as administrator";
        }
        return false;
    }
    handle_ = handle;
    pid_ = pid;
    char path[MAX_PATH] = {0};
    DWORD size = sizeof(path);
    if (QueryFullProcessImageNameA(handle, 0, path, &size)) {
        name_ = baseName(path);
    } else {
        name_ = "pid-" + std::to_string(pid);
    }
    open_ = true;
    return true;
}

void Target::close() {
    if (handle_) {
        CloseHandle(static_cast<HANDLE>(handle_));
        handle_ = nullptr;
    }
    open_ = false;
    pid_ = 0;
    name_.clear();
}

bool Target::alive() const {
    if (!open_ || !handle_) return false;
    DWORD code = 0;
    if (!GetExitCodeProcess(static_cast<HANDLE>(handle_), &code)) return false;
    return code == STILL_ACTIVE;
}

bool Target::regions(std::vector<MemoryRegion>* out, std::string* error) const {
    if (!open_ || !handle_) {
        if (error) *error = "not attached";
        return false;
    }
    out->clear();
    MEMORY_BASIC_INFORMATION info{};
    uintptr_t address = 0;
    while (VirtualQueryEx(static_cast<HANDLE>(handle_), reinterpret_cast<LPCVOID>(address), &info,
                          sizeof(info)) == sizeof(info)) {
        const uintptr_t base = reinterpret_cast<uintptr_t>(info.BaseAddress);
        const uintptr_t next = base + info.RegionSize;
        const DWORD prot = info.Protect & 0xff;
        const bool writable = info.State == MEM_COMMIT && info.Type != MEM_IMAGE &&
                              (prot == PAGE_READWRITE || prot == PAGE_WRITECOPY ||
                               prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY);
        if (writable && info.RegionSize > 0) {
            out->push_back({base, static_cast<std::size_t>(info.RegionSize), ""});
        }
        if (next <= address) break;
        address = next;
    }
    return true;
}

std::string Target::describeAddress(uintptr_t address) const {
    if (!open_ || !handle_) return {};
    MEMORY_BASIC_INFORMATION info{};
    if (VirtualQueryEx(static_cast<HANDLE>(handle_), reinterpret_cast<LPCVOID>(address), &info,
                       sizeof(info)) != sizeof(info)) {
        return {};
    }
    char path[MAX_PATH] = {0};
    if (info.Type == MEM_IMAGE &&
        K32GetMappedFileNameA(static_cast<HANDLE>(handle_), info.AllocationBase, path,
                           sizeof(path) - 1) > 0) {
        std::string full = path;
        const std::size_t slash = full.find_last_of("\\/");
        if (slash != std::string::npos) full = full.substr(slash + 1);
        return full;
    }
    if (info.Type == MEM_MAPPED) return "[mapped]";
    return info.RegionSize >= 1024 * 1024 ? "[big private block]" : "[private]";
}

bool Target::read(uintptr_t address, void* buffer, std::size_t size) const {
    if (!open_ || !handle_) return false;
    SIZE_T done = 0;
    return ReadProcessMemory(static_cast<HANDLE>(handle_), reinterpret_cast<LPCVOID>(address),
                             buffer, size, &done) != 0 && done == size;
}

bool Target::write(uintptr_t address, const void* buffer, std::size_t size) const {
    if (!open_ || !handle_) return false;
    SIZE_T done = 0;
    return WriteProcessMemory(static_cast<HANDLE>(handle_), reinterpret_cast<LPVOID>(address),
                              buffer, size, &done) != 0 && done == size;
}

#else  // POSIX

namespace {

std::string readFile(const std::string& path) {
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return {};
    std::string out;
    char buffer[4096];
    std::size_t got;
    while ((got = std::fread(buffer, 1, sizeof(buffer), file)) > 0) {
        out.append(buffer, got);
    }
    std::fclose(file);
    return out;
}

std::string trim(const std::string& text) {
    std::size_t begin = text.find_first_not_of(" \t\r\n");
    if (begin == std::string::npos) return {};
    std::size_t end = text.find_last_not_of(" \t\r\n");
    return text.substr(begin, end - begin + 1);
}

std::string processName(uint32_t pid) {
    std::string name = trim(readFile("/proc/" + std::to_string(pid) + "/comm"));
    if (!name.empty()) return name;
    std::string cmdline = readFile("/proc/" + std::to_string(pid) + "/cmdline");
    std::size_t nul = cmdline.find('\0');
    if (nul != std::string::npos) cmdline = cmdline.substr(0, nul);
    std::size_t slash = cmdline.find_last_of('/');
    if (slash != std::string::npos) cmdline = cmdline.substr(slash + 1);
    return cmdline.empty() ? ("pid-" + std::to_string(pid)) : cmdline;
}

}  // namespace

std::vector<ProcessEntry> Target::list(std::string* error) {
    (void) error;
    std::vector<ProcessEntry> out;
    DIR* dir = opendir("/proc");
    if (!dir) return out;
    while (dirent* entry = readdir(dir)) {
        if (entry->d_name[0] < '0' || entry->d_name[0] > '9') continue;
        uint32_t pid = static_cast<uint32_t>(std::strtoul(entry->d_name, nullptr, 10));
        if (pid == 0) continue;
        std::string name = processName(pid);
        if (!name.empty()) out.push_back({pid, name});
    }
    closedir(dir);
    std::sort(out.begin(), out.end(), [](const ProcessEntry& a, const ProcessEntry& b) {
        return strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    return out;
}

Target::~Target() { close(); }

bool Target::open(uint32_t pid, std::string* error) {
    close();
    std::string mem = "/proc/" + std::to_string(pid) + "/mem";
    int fd = ::open(mem.c_str(), O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        if (error) {
            *error = "cannot open " + mem + ": " + std::strerror(errno) +
                     " (same user required; on some systems set "
                     "/proc/sys/kernel/yama/ptrace_scope=0)";
        }
        return false;
    }
    fd_ = fd;
    pid_ = pid;
    name_ = processName(pid);
    open_ = true;
    return true;
}

void Target::close() {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    open_ = false;
    pid_ = 0;
    name_.clear();
}

bool Target::alive() const {
    if (!open_) return false;
    std::string stat = readFile("/proc/" + std::to_string(pid_) + "/stat");
    if (stat.empty()) return false;
    std::size_t close = stat.rfind(')');
    if (close == std::string::npos || close + 2 >= stat.size()) return false;
    return stat[close + 2] != 'Z' && stat[close + 2] != 'X';
}

bool Target::regions(std::vector<MemoryRegion>* out, std::string* error) const {
    if (!open_) {
        if (error) *error = "not attached";
        return false;
    }
    out->clear();
    std::string maps = readFile("/proc/" + std::to_string(pid_) + "/maps");
    if (maps.empty()) {
        if (error) *error = "cannot read /proc/" + std::to_string(pid_) + "/maps";
        return false;
    }
    std::size_t pos = 0;
    while (pos < maps.size()) {
        std::size_t end = maps.find('\n', pos);
        if (end == std::string::npos) end = maps.size();
        std::string line = maps.substr(pos, end - pos);
        pos = end + 1;
        unsigned long begin = 0, stop = 0;
        char perms[5] = {0};
        if (std::sscanf(line.c_str(), "%lx-%lx %4s", &begin, &stop, perms) != 3) continue;
        const bool readable = perms[0] == 'r';
        const bool writable = perms[1] == 'w';
        const bool shared = perms[3] == 's';
        if (!readable || !writable || shared) continue;
        if (stop <= begin) continue;
        std::size_t pathStart = line.find('/');
        std::string path = pathStart == std::string::npos ? std::string() : line.substr(pathStart);
        // Device mappings and fake ranges are not worth scanning.
        if (path.rfind("/dev/", 0) == 0) continue;
        if (!path.empty() && path[0] == '[' && path.compare(0, 5, "[vdso") != 0 &&
            path.compare(0, 5, "[heap") != 0 && path.compare(0, 5, "[stack") != 0) {
            continue;
        }
        out->push_back({static_cast<uintptr_t>(begin),
                        static_cast<std::size_t>(stop - begin), path});
    }
    return true;
}

std::string Target::describeAddress(uintptr_t address) const {
    if (!open_) return {};
    std::vector<MemoryRegion> all;
    std::string error;
    if (!regions(&all, &error)) return {};
    for (const MemoryRegion& region : all) {
        if (address < region.base || address >= region.base + region.size) continue;
        if (region.path.rfind("[heap", 0) == 0) return "[heap]";
        if (region.path.rfind("[stack", 0) == 0) return "[stack]";
        if (!region.path.empty() && region.path[0] != '[') {
            std::string name = region.path;
            const std::size_t slash = name.find_last_of('/');
            if (slash != std::string::npos) name = name.substr(slash + 1);
            if (!name.empty()) return name;
        }
        return "[private]";
    }
    return {};
}

bool Target::read(uintptr_t address, void* buffer, std::size_t size) const {
    if (!open_ || size == 0) return false;
#ifdef __linux__
    struct iovec local{};
    local.iov_base = buffer;
    local.iov_len = size;
    struct iovec remote{};
    remote.iov_base = reinterpret_cast<void*>(address);
    remote.iov_len = size;
    ssize_t got = process_vm_readv(static_cast<pid_t>(pid_), &local, 1, &remote, 1, 0);
    if (got == static_cast<ssize_t>(size)) return true;
    const ssize_t read = ::pread(fd_, buffer, size, static_cast<off_t>(address));
    return read == static_cast<ssize_t>(size);
#else
    const ssize_t read = ::pread(fd_, buffer, size, static_cast<off_t>(address));
    return read == static_cast<ssize_t>(size);
#endif
}

bool Target::write(uintptr_t address, const void* buffer, std::size_t size) const {
    if (!open_ || size == 0) return false;
#ifdef __linux__
    struct iovec local{};
    local.iov_base = const_cast<void*>(buffer);
    local.iov_len = size;
    struct iovec remote{};
    remote.iov_base = reinterpret_cast<void*>(address);
    remote.iov_len = size;
    ssize_t put = process_vm_writev(static_cast<pid_t>(pid_), &local, 1, &remote, 1, 0);
    if (put == static_cast<ssize_t>(size)) return true;
    const ssize_t wrote = ::pwrite(fd_, buffer, size, static_cast<off_t>(address));
    return wrote == static_cast<ssize_t>(size);
#else
    const ssize_t wrote = ::pwrite(fd_, buffer, size, static_cast<off_t>(address));
    return wrote == static_cast<ssize_t>(size);
#endif
}

#endif

bool Target::findByName(const std::string& name, std::vector<ProcessEntry>* matches,
                        std::string* error) {
    matches->clear();
    std::vector<ProcessEntry> all = list(error);
    for (const ProcessEntry& entry : all) {
        if (containsIgnoreCase(entry.name, name)) {
            matches->push_back(entry);
        }
    }
    return !matches->empty();
}

}  // namespace guardian
