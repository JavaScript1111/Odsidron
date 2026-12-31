#include "guardian/scanner.h"

#include <algorithm>
#include <cstring>
#include <strings.h>

namespace guardian {

bool filterFromName(const std::string& name, FilterKind* out) {
    struct Alias {
        const char* name;
        FilterKind kind;
    };
    static const Alias aliases[] = {
        {"eq", FilterKind::Equal},        {"=", FilterKind::Equal},
        {"equal", FilterKind::Equal},     {"ne", FilterKind::NotEqual},
        {"!=", FilterKind::NotEqual},     {"gt", FilterKind::Greater},
        {">", FilterKind::Greater},       {"lt", FilterKind::Less},
        {"<", FilterKind::Less},          {"inc", FilterKind::Increased},
        {"increased", FilterKind::Increased}, {"dec", FilterKind::Decreased},
        {"decreased", FilterKind::Decreased}, {"chg", FilterKind::Changed},
        {"changed", FilterKind::Changed},     {"unc", FilterKind::Unchanged},
        {"unchanged", FilterKind::Unchanged},
    };
    for (const Alias& alias : aliases) {
        if (strcasecmp(name.c_str(), alias.name) == 0) {
            *out = alias.kind;
            return true;
        }
    }
    return false;
}

const char* filterName(FilterKind kind) {
    switch (kind) {
        case FilterKind::Equal: return "eq";
        case FilterKind::NotEqual: return "ne";
        case FilterKind::Greater: return "gt";
        case FilterKind::Less: return "lt";
        case FilterKind::Increased: return "inc";
        case FilterKind::Decreased: return "dec";
        case FilterKind::Changed: return "chg";
        case FilterKind::Unchanged: return "unc";
    }
    return "?";
}

void Scanner::setType(ValueType type) {
    if (type == type_) return;
    type_ = type;
    clear();
}

void Scanner::clear() {
    hits_.clear();
    snapshot_.clear();
    snapshotBytes_ = 0;
    truncated_ = false;
}

bool Scanner::matches(FilterKind kind, uint64_t previous, uint64_t current, bool hasReference,
                      uint64_t reference) const {
    switch (kind) {
        case FilterKind::Equal:
            return hasReference && compareValue(type_, current, reference) == 0;
        case FilterKind::NotEqual:
            return !hasReference || compareValue(type_, current, reference) != 0;
        case FilterKind::Greater:
            return hasReference && compareValue(type_, current, reference) > 0;
        case FilterKind::Less:
            return hasReference && compareValue(type_, current, reference) < 0;
        case FilterKind::Increased:
            return compareValue(type_, current, previous) > 0;
        case FilterKind::Decreased:
            return compareValue(type_, current, previous) < 0;
        case FilterKind::Changed:
            return compareValue(type_, current, previous) != 0;
        case FilterKind::Unchanged:
            return compareValue(type_, current, previous) == 0;
    }
    return false;
}

bool Scanner::scanExact(const Target& target, const std::string& valueText, std::string* error) {
    uint64_t wanted = 0;
    if (!parseValue(type_, valueText, &wanted)) {
        if (error) *error = std::string("cannot read ") + valueText + " as " + valueName(type_);
        return false;
    }
    std::vector<MemoryRegion> regions;
    if (!target.regions(&regions, error)) return false;

    clear();
    const std::size_t align = valueSize(type_);
    std::vector<uint8_t> buffer;
    for (const MemoryRegion& region : regions) {
        if (region.size > limits_.maxRegionBytes) continue;
        const std::size_t chunk = std::max<std::size_t>(limits_.chunkBytes, align);
        for (std::size_t offset = 0; offset + align <= region.size; offset += chunk) {
            std::size_t size = std::min(chunk, region.size - offset);
            if (size < align) break;
            buffer.resize(size);
            const uintptr_t base = region.base + offset;
            if (!target.read(base, buffer.data(), size)) continue;
            for (std::size_t i = 0; i + align <= size; i += align) {
                const uintptr_t address = base + i;
                if (address % align != 0) continue;
                const uint64_t raw = rawFromBytes(buffer.data() + i, type_);
                if (compareValue(type_, raw, wanted) != 0) continue;
                if (hits_.size() >= limits_.maxHits) {
                    truncated_ = true;
                    break;
                }
                hits_.push_back({address, raw});
            }
            if (truncated_) break;
        }
        if (truncated_) break;
    }
    return true;
}

bool Scanner::scanSnapshot(const Target& target, std::string* error) {
    std::vector<MemoryRegion> regions;
    if (!target.regions(&regions, error)) return false;

    clear();
    const std::size_t align = valueSize(type_);
    for (const MemoryRegion& region : regions) {
        if (snapshotBytes_ >= limits_.maxSnapshotBytes) {
            truncated_ = true;
            break;
        }
        if (region.size > limits_.maxRegionBytes) continue;
        std::size_t allowed = std::min(region.size,
                                       limits_.maxSnapshotBytes - snapshotBytes_);
        allowed -= allowed % align;
        if (allowed < align) break;
        SnapshotBlock block;
        block.base = region.base;
        block.bytes.resize(allowed);
        if (!target.read(block.base, block.bytes.data(), allowed)) continue;
        snapshotBytes_ += allowed;
        snapshot_.push_back(std::move(block));
    }
    return !snapshot_.empty();
}

bool Scanner::scanFromSnapshot(const Target& target, FilterKind kind, uint64_t reference,
                               std::string* error) {
    (void) error;
    const std::size_t align = valueSize(type_);
    const bool needsReference = kind == FilterKind::Equal || kind == FilterKind::NotEqual ||
                                kind == FilterKind::Greater || kind == FilterKind::Less;
    std::vector<uint8_t> current;
    std::vector<Hit> kept;
    for (const SnapshotBlock& block : snapshot_) {
        const std::size_t chunk = std::max<std::size_t>(limits_.chunkBytes, align);
        for (std::size_t offset = 0; offset + align <= block.bytes.size(); offset += chunk) {
            std::size_t size = std::min(chunk, block.bytes.size() - offset);
            if (size < align) break;
            current.resize(size);
            const uintptr_t base = block.base + offset;
            if (!target.read(base, current.data(), size)) continue;
            for (std::size_t i = 0; i + align <= size; i += align) {
                const uintptr_t address = base + i;
                if (address % align != 0) continue;
                const uint64_t previous = rawFromBytes(block.bytes.data() + offset + i, type_);
                const uint64_t value = rawFromBytes(current.data() + i, type_);
                if (!matches(kind, previous, value, needsReference, reference)) continue;
                if (kept.size() >= limits_.maxHits) {
                    truncated_ = true;
                    break;
                }
                kept.push_back({address, value});
            }
            if (truncated_) break;
        }
        if (truncated_) break;
    }
    snapshot_.clear();
    snapshotBytes_ = 0;
    hits_ = std::move(kept);
    return true;
}

bool Scanner::scanFromHits(const Target& target, FilterKind kind, uint64_t reference,
                           std::string* error) {
    (void) error;
    const std::size_t align = valueSize(type_);
    const bool needsReference = kind == FilterKind::Equal || kind == FilterKind::NotEqual ||
                                kind == FilterKind::Greater || kind == FilterKind::Less;
    std::vector<Hit> kept;
    kept.reserve(hits_.size());
    uint8_t buffer[8] = {0};
    for (const Hit& hit : hits_) {
        if (!target.read(hit.address, buffer, align)) continue;
        const uint64_t value = rawFromBytes(buffer, type_);
        if (!matches(kind, hit.raw, value, needsReference, reference)) continue;
        kept.push_back({hit.address, value});
    }
    hits_ = std::move(kept);
    return true;
}

bool Scanner::nextScan(const Target& target, FilterKind kind, const std::string& valueText,
                       std::string* error) {
    uint64_t reference = 0;
    const bool needsValue = kind == FilterKind::Equal || kind == FilterKind::NotEqual ||
                            kind == FilterKind::Greater || kind == FilterKind::Less;
    if (needsValue && !parseValue(type_, valueText, &reference)) {
        if (error) {
            *error = std::string("the ") + filterName(kind) + " filter needs a number";
        }
        return false;
    }
    if (hasSnapshot()) return scanFromSnapshot(target, kind, reference, error);
    if (hasResults()) return scanFromHits(target, kind, reference, error);
    if (error) *error = "nothing to filter yet, run a scan first";
    return false;
}

bool Scanner::readHit(const Target& target, std::size_t index, uint64_t* raw) const {
    if (index >= hits_.size()) return false;
    uint8_t buffer[8] = {0};
    if (!target.read(hits_[index].address, buffer, valueSize(type_))) return false;
    *raw = rawFromBytes(buffer, type_);
    return true;
}

}  // namespace guardian
