#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "guardian/process.h"
#include "guardian/value.h"

namespace guardian {

// A surviving address plus the value it last had when it was accepted.
struct Hit {
    uintptr_t address = 0;
    uint64_t raw = 0;
};

enum class FilterKind {
    Equal,
    NotEqual,
    Greater,
    Less,
    Increased,
    Decreased,
    Changed,
    Unchanged,
};

bool filterFromName(const std::string& name, FilterKind* out);
const char* filterName(FilterKind kind);

struct ScanLimits {
    std::size_t maxHits = 4000000;         // ~64 MB of results at most
    std::size_t maxSnapshotBytes = 96u << 20;  // "unknown value" snapshot cap
    std::size_t maxRegionBytes = 1024u << 20;  // per mapping cap, skips huge reservations
    std::size_t chunkBytes = 4u << 20;     // one read per chunk
};

// Two phase search, exactly like GameGuardian/Cheat Engine:
//   first scan  -> exact value, or a snapshot of everything for "unknown value"
//   next scan   -> keep only addresses that changed the way you asked for
class Scanner {
public:
    Scanner() = default;

    void setLimits(const ScanLimits& limits) { limits_ = limits; }
    const ScanLimits& limits() const { return limits_; }

    void setType(ValueType type);
    ValueType type() const { return type_; }

    // Drops results and the snapshot, keeps the value type.
    void clear();

    bool hasResults() const { return !hits_.empty(); }
    bool hasSnapshot() const { return !snapshot_.empty(); }
    bool hasSession() const { return hasResults() || hasSnapshot(); }
    bool truncated() const { return truncated_; }

    const std::vector<Hit>& hits() const { return hits_; }
    std::size_t snapshotBytes() const { return snapshotBytes_; }

    // First scan: every aligned address whose typed value equals `valueText`.
    bool scanExact(const Target& target, const std::string& valueText, std::string* error);

    // First scan for "I don't know the value yet": copies writable memory.
    bool scanSnapshot(const Target& target, std::string* error);

    // Next scan. `valueText` is ignored for the relative filters.
    bool nextScan(const Target& target, FilterKind kind, const std::string& valueText,
                  std::string* error);

    // Reads one hit back from the target (for the results list).
    bool readHit(const Target& target, std::size_t index, uint64_t* raw) const;

private:
    struct SnapshotBlock {
        uintptr_t base = 0;
        std::vector<uint8_t> bytes;
    };

    bool matches(FilterKind kind, uint64_t previous, uint64_t current, bool hasReference,
                 uint64_t reference) const;
    bool scanFromSnapshot(const Target& target, FilterKind kind, uint64_t reference,
                          std::string* error);
    bool scanFromHits(const Target& target, FilterKind kind, uint64_t reference,
                      std::string* error);

    ScanLimits limits_;
    ValueType type_ = ValueType::I32;
    std::vector<Hit> hits_;
    std::vector<SnapshotBlock> snapshot_;
    std::size_t snapshotBytes_ = 0;
    bool truncated_ = false;
};

}  // namespace guardian
