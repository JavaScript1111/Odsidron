#include "guardian/freezer.h"

#include <chrono>
#include <cstring>

namespace guardian {

Freezer::~Freezer() { stop(); }

void Freezer::add(uintptr_t address, ValueType type, uint64_t raw) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (FrozenValue& value : values_) {
        if (value.address == address && value.type == type) {
            value.raw = raw;
            return;
        }
    }
    values_.push_back({address, type, raw});
}

bool Freezer::remove(std::size_t index) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (index >= values_.size()) return false;
    values_.erase(values_.begin() + static_cast<std::ptrdiff_t>(index));
    return true;
}

void Freezer::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    values_.clear();
}

std::vector<FrozenValue> Freezer::entries() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return values_;
}

std::size_t Freezer::size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return values_.size();
}

std::size_t Freezer::writeOnce() {
    if (!target_ || !target_->isOpen()) return 0;
    std::vector<FrozenValue> snapshot;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot = values_;
    }
    std::size_t written = 0;
    for (const FrozenValue& value : snapshot) {
        const std::size_t size = valueSize(value.type);
        const uint64_t raw = value.raw;
        if (target_->write(value.address, &raw, size)) {
            ++written;
            writes_.fetch_add(1);
        }
    }
    return written;
}

void Freezer::start(int intervalMs) {
    intervalMs_.store(intervalMs);
    if (running_.exchange(true)) {
        return;
    }
    thread_ = std::thread([this] { loop(); });
}

void Freezer::stop() {
    if (!running_.exchange(false)) {
        if (thread_.joinable()) thread_.join();
        return;
    }
    if (thread_.joinable()) thread_.join();
}

void Freezer::loop() {
    while (running_.load()) {
        writeOnce();
        std::this_thread::sleep_for(std::chrono::milliseconds(intervalMs_.load()));
    }
}

}  // namespace guardian
