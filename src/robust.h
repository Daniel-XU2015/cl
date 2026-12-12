// robust.h - shared resource limits and byte-level validation for mycl's
// text-processing modes (-format / -fuzz). All limits are deliberately
// generous enough for real source files but hard-capped so hostile input
// cannot turn a linear path into an unbounded one.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace robust {

// A 1 MB single token must be accepted; larger whole inputs are rejected.
constexpr size_t MaxInputBytes = 32u * 1024u * 1024u;
constexpr size_t MaxTokenBytes = 4u * 1024u * 1024u;
constexpr size_t MaxTokenCount = 2000000u;
constexpr size_t MaxNestingDepth = 4096u;

// Stricter budgets used by the fuzzer so a pathological case cannot make a
// single iteration take unbounded time. The formatter enforces this too.
constexpr uint64_t MinOpBudget = 8000000ull;
constexpr uint64_t OpBudgetPerToken = 200ull;

inline uint64_t opBudgetFor(size_t tokens) {
    uint64_t b = MinOpBudget + (uint64_t)tokens * OpBudgetPerToken;
    return b > 400000000ull ? 400000000ull : b;
}

// Validates a UTF-8 byte sequence without decoding code points beyond what is
// needed to reject malformed lead/continuation bytes and overlong forms.
inline bool validUtf8(const std::string& s) {
    const unsigned char* p = (const unsigned char*)s.data();
    size_t n = s.size(), i = 0;
    while (i < n) {
        unsigned char c = p[i];
        if (c < 0x80) { ++i; continue; }
        size_t need;
        unsigned char lo = 0x80, hi = 0xBF;
        if (c >= 0xC2 && c <= 0xDF) { need = 1; }
        else if (c == 0xE0) { need = 2; lo = 0xA0; }
        else if (c >= 0xE1 && c <= 0xEC) { need = 2; }
        else if (c == 0xED) { need = 2; hi = 0x9F; } // exclude surrogates
        else if (c >= 0xEE && c <= 0xEF) { need = 2; }
        else if (c == 0xF0) { need = 3; lo = 0x90; }
        else if (c >= 0xF1 && c <= 0xF3) { need = 3; }
        else if (c == 0xF4) { need = 3; hi = 0x8F; }
        else return false;
        if (i + need >= n) return false;
        if (p[i + 1] < lo || p[i + 1] > hi) return false;
        for (size_t k = 2; k <= need; ++k)
            if (p[i + k] < 0x80 || p[i + k] > 0xBF) return false;
        i += need + 1;
    }
    return true;
}

// Deterministic xorshift64* PRNG so fuzz failures are reproducible from seed.
class Rng {
public:
    explicit Rng(uint64_t seed) : s_(seed ? seed : 0x9E3779B97F4A7C15ull) {}
    uint64_t next() {
        s_ ^= s_ >> 12;
        s_ ^= s_ << 25;
        s_ ^= s_ >> 27;
        return s_ * 2685821657736338717ull;
    }
    uint32_t below(uint32_t n) { return n ? (uint32_t)(next() % n) : 0; }
private:
    uint64_t s_;
};

} // namespace robust
