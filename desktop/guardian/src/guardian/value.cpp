#include "guardian/value.h"

#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif

namespace guardian {
namespace {

template <class T>
T loadAs(uint64_t raw) {
    T value{};
    std::memcpy(&value, &raw, sizeof(T));
    return value;
}

template <class T>
uint64_t storeAs(T value) {
    uint64_t raw = 0;
    std::memcpy(&raw, &value, sizeof(T));
    return raw;
}

bool parseInt(const std::string& text, long long minValue, unsigned long long maxValue,
              long long* out) {
    if (text.empty()) return false;
    errno = 0;
    char* end = nullptr;
    long long value = std::strtoll(text.c_str(), &end, 0);
    if (errno != 0 || end == text.c_str() || *end != '\0') {
        // Values above LLONG_MAX (only reachable for u64) are re-read unsigned.
        unsigned long long uvalue = std::strtoull(text.c_str(), &end, 0);
        if (errno != 0 || end == text.c_str() || *end != '\0') return false;
        if (uvalue > maxValue) return false;
        *out = static_cast<long long>(static_cast<unsigned long long>(uvalue));
        return true;
    }
    if (value < minValue) return false;
    if (value > 0 && static_cast<unsigned long long>(value) > maxValue) return false;
    *out = value;
    return true;
}

bool parseDouble(const std::string& text, double* out) {
    if (text.empty()) return false;
    errno = 0;
    char* end = nullptr;
    double value = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || *end != '\0') return false;
    if (errno == ERANGE) return false;
    *out = value;
    return true;
}

}  // namespace

std::size_t valueSize(ValueType type) {
    switch (type) {
        case ValueType::I8:
        case ValueType::U8:
            return 1;
        case ValueType::I16:
        case ValueType::U16:
            return 2;
        case ValueType::I32:
        case ValueType::U32:
        case ValueType::F32:
            return 4;
        default:
            return 8;
    }
}

const char* valueName(ValueType type) {
    switch (type) {
        case ValueType::I8: return "i8";
        case ValueType::U8: return "u8";
        case ValueType::I16: return "i16";
        case ValueType::U16: return "u16";
        case ValueType::I32: return "i32";
        case ValueType::U32: return "u32";
        case ValueType::I64: return "i64";
        case ValueType::U64: return "u64";
        case ValueType::F32: return "f32";
        case ValueType::F64: return "f64";
    }
    return "?";
}

bool valueTypeFromName(const std::string& name, ValueType* out) {
    for (int i = 0; i < kValueTypeCount; ++i) {
        ValueType type = static_cast<ValueType>(i);
        if (strcasecmp(name.c_str(), valueName(type)) == 0) {
            *out = type;
            return true;
        }
    }
    // Friendly aliases.
    if (strcasecmp(name.c_str(), "int") == 0 || strcasecmp(name.c_str(), "int32") == 0) {
        *out = ValueType::I32;
        return true;
    }
    if (strcasecmp(name.c_str(), "float") == 0) {
        *out = ValueType::F32;
        return true;
    }
    if (strcasecmp(name.c_str(), "double") == 0) {
        *out = ValueType::F64;
        return true;
    }
    if (strcasecmp(name.c_str(), "long") == 0 || strcasecmp(name.c_str(), "int64") == 0) {
        *out = ValueType::I64;
        return true;
    }
    return false;
}

bool parseValue(ValueType type, const std::string& text, uint64_t* raw) {
    long long ivalue = 0;
    double dvalue = 0;
    switch (type) {
        case ValueType::I8:
            if (!parseInt(text, -128, 127, &ivalue)) return false;
            *raw = storeAs(static_cast<int8_t>(ivalue));
            return true;
        case ValueType::U8:
            if (!parseInt(text, 0, 255, &ivalue)) return false;
            *raw = storeAs(static_cast<uint8_t>(ivalue));
            return true;
        case ValueType::I16:
            if (!parseInt(text, -32768, 32767, &ivalue)) return false;
            *raw = storeAs(static_cast<int16_t>(ivalue));
            return true;
        case ValueType::U16:
            if (!parseInt(text, 0, 65535, &ivalue)) return false;
            *raw = storeAs(static_cast<uint16_t>(ivalue));
            return true;
        case ValueType::I32:
            if (!parseInt(text, -2147483648LL, 2147483647LL, &ivalue)) return false;
            *raw = storeAs(static_cast<int32_t>(ivalue));
            return true;
        case ValueType::U32:
            if (!parseInt(text, 0, 4294967295LL, &ivalue)) return false;
            *raw = storeAs(static_cast<uint32_t>(ivalue));
            return true;
        case ValueType::I64:
            if (!parseInt(text, LLONG_MIN, LLONG_MAX, &ivalue)) return false;
            *raw = storeAs(static_cast<int64_t>(ivalue));
            return true;
        case ValueType::U64:
            if (!parseInt(text, 0, ULLONG_MAX, &ivalue)) return false;
            *raw = storeAs(static_cast<uint64_t>(static_cast<unsigned long long>(ivalue)));
            return true;
        case ValueType::F32:
            if (!parseDouble(text, &dvalue)) return false;
            *raw = storeAs(static_cast<float>(dvalue));
            return true;
        case ValueType::F64:
            if (!parseDouble(text, &dvalue)) return false;
            *raw = storeAs(dvalue);
            return true;
    }
    return false;
}

std::string formatValue(ValueType type, uint64_t raw) {
    switch (type) {
        case ValueType::I8: return std::to_string(loadAs<int8_t>(raw));
        case ValueType::U8: return std::to_string(loadAs<uint8_t>(raw));
        case ValueType::I16: return std::to_string(loadAs<int16_t>(raw));
        case ValueType::U16: return std::to_string(loadAs<uint16_t>(raw));
        case ValueType::I32: return std::to_string(loadAs<int32_t>(raw));
        case ValueType::U32: return std::to_string(loadAs<uint32_t>(raw));
        case ValueType::I64: return std::to_string(loadAs<int64_t>(raw));
        case ValueType::U64: return std::to_string(loadAs<uint64_t>(raw));
        case ValueType::F32: {
            float value = loadAs<float>(raw);
            char text[64];
            std::snprintf(text, sizeof(text), "%g", static_cast<double>(value));
            return text;
        }
        case ValueType::F64: {
            char text[64];
            std::snprintf(text, sizeof(text), "%g", loadAs<double>(raw));
            return text;
        }
    }
    return "?";
}

int compareValue(ValueType type, uint64_t a, uint64_t b) {
    auto cmp = [](auto x, auto y) {
        if (x < y) return -1;
        if (y < x) return 1;
        return 0;
    };
    switch (type) {
        case ValueType::I8: return cmp(loadAs<int8_t>(a), loadAs<int8_t>(b));
        case ValueType::U8: return cmp(loadAs<uint8_t>(a), loadAs<uint8_t>(b));
        case ValueType::I16: return cmp(loadAs<int16_t>(a), loadAs<int16_t>(b));
        case ValueType::U16: return cmp(loadAs<uint16_t>(a), loadAs<uint16_t>(b));
        case ValueType::I32: return cmp(loadAs<int32_t>(a), loadAs<int32_t>(b));
        case ValueType::U32: return cmp(loadAs<uint32_t>(a), loadAs<uint32_t>(b));
        case ValueType::I64: return cmp(loadAs<int64_t>(a), loadAs<int64_t>(b));
        case ValueType::U64: return cmp(loadAs<uint64_t>(a), loadAs<uint64_t>(b));
        case ValueType::F32: return cmp(loadAs<float>(a), loadAs<float>(b));
        case ValueType::F64: return cmp(loadAs<double>(a), loadAs<double>(b));
    }
    return 0;
}

bool extractNumber(const std::string& text, std::string* out) {
    std::size_t i = 0;
    while (i < text.size()) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        const bool digit = c >= '0' && c <= '9';
        const bool sign = (c == '-' || c == '+') && i + 1 < text.size() &&
                          text[i + 1] >= '0' && text[i + 1] <= '9';
        if (!digit && !sign) {
            ++i;
            continue;
        }
        std::size_t start = i;
        if (sign) ++i;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9') ++i;
        if (i < text.size() && text[i] == '.' && i + 1 < text.size() && text[i + 1] >= '0' &&
            text[i + 1] <= '9') {
            ++i;
            while (i < text.size() && text[i] >= '0' && text[i] <= '9') ++i;
        }
        // Skip thousands separators: 1 234 / 1,234 -> 1234 is left to the caller.
        std::string number = text.substr(start, i - start);
        if (number == "-" || number == "+") return false;
        *out = number;
        return true;
    }
    return false;
}

uint64_t rawFromBytes(const uint8_t* bytes, ValueType type) {
    uint64_t raw = 0;
    std::memcpy(&raw, bytes, valueSize(type));
    return raw;
}

}  // namespace guardian
