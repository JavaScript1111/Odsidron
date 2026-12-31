#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace guardian {

// Value types a game stores numbers in. "raw" always holds the little-endian
// bit pattern in its low bytes, so one uint64_t can carry any of them.
enum class ValueType : uint8_t {
    I8 = 0,
    U8,
    I16,
    U16,
    I32,
    U32,
    I64,
    U64,
    F32,
    F64,
};

constexpr int kValueTypeCount = 10;

std::size_t valueSize(ValueType type);
const char* valueName(ValueType type);
bool valueTypeFromName(const std::string& name, ValueType* out);

// Parses text ("100", "-5", "3.5") into the raw bit pattern of `type`.
bool parseValue(ValueType type, const std::string& text, uint64_t* raw);

// Formats a raw bit pattern the way a game would show it.
std::string formatValue(ValueType type, uint64_t raw);

// Three-way numeric comparison of two raw values of the same type.
int compareValue(ValueType type, uint64_t a, uint64_t b);

// Pulls the first number out of arbitrary text ("Здоровье: 52/100" -> "52").
// Used when the value is taken from the game window instead of typed.
bool extractNumber(const std::string& text, std::string* out);

// Reads `size` bytes from a buffer in the same way the scanner does.
uint64_t rawFromBytes(const uint8_t* bytes, ValueType type);

}  // namespace guardian
