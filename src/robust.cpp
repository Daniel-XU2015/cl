// robust.cpp - out-of-line definitions for helpers previously inline in
// robust.h. mycl's self-host frontend has no #include expansion, so keeping
// these bodies in a .cpp is what puts robust_* / Rng_* into obj symbol tables.
#include "robust.h"

namespace robust {

uint64_t opBudgetFor(size_t tokens) {
    uint64_t b = MinOpBudget + (uint64_t)tokens * OpBudgetPerToken;
    return b > (uint64_t)400000000 ? (uint64_t)400000000 : b;
}

bool validUtf8(const std::string& s) {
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
        else if (c == 0xED) { need = 2; hi = 0x9F; }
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

uint64_t Rng::next() {
    s_ ^= s_ >> 12;
    s_ ^= s_ << 25;
    s_ ^= s_ >> 27;
    return s_ * (uint64_t)2685821657736338717;
}

uint32_t Rng::below(uint32_t n) {
    return n ? (uint32_t)(next() % n) : 0;
}

} // namespace robust
