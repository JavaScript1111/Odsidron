#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

#include "guardian/process.h"
#include "guardian/value.h"

namespace guardian {

struct FrozenValue {
    uintptr_t address = 0;
    ValueType type = ValueType::I32;
    uint64_t raw = 0;
};

// Rewrites a list of addresses on a timer: that is what "edit in real time"
// means for a game - the game keeps changing the value, we keep putting it back.
class Freezer {
public:
    Freezer() = default;
    ~Freezer();

    Freezer(const Freezer&) = delete;
    Freezer& operator=(const Freezer&) = delete;

    // The target must outlive the freezer.
    void setTarget(const Target* target) { target_ = target; }

    void add(uintptr_t address, ValueType type, uint64_t raw);
    bool remove(std::size_t index);
    void clear();

    std::vector<FrozenValue> entries() const;
    std::size_t size() const;

    // Writes every frozen value once, returns how many writes succeeded.
    std::size_t writeOnce();

    void start(int intervalMs = 20);
    void stop();
    bool running() const { return running_.load(); }
    std::uint64_t totalWrites() const { return writes_.load(); }

private:
    void loop();

    const Target* target_ = nullptr;
    mutable std::mutex mutex_;
    std::vector<FrozenValue> values_;
    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<std::uint64_t> writes_{0};
    std::atomic<int> intervalMs_{20};
};

}  // namespace guardian
