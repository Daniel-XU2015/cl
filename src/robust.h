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
constexpr size_t MaxInputBytes = 32 * 1024 * 1024;
constexpr size_t MaxTokenBytes = 4 * 1024 * 1024;
constexpr size_t MaxTokenCount = 2000000;
constexpr size_t MaxNestingDepth = 4096;

// Stricter budgets used by the fuzzer so a pathological case cannot make a
// single iteration take unbounded time. The formatter enforces this too.
constexpr uint64_t MinOpBudget = 8000000ull;
constexpr uint64_t OpBudgetPerToken = 200ull;

// Out-of-line: the self-host frontend does not expand #include, so inline
// bodies here would become unresolved stubs in generation 1.
uint64_t opBudgetFor(size_t tokens);

// Validates a UTF-8 byte sequence without decoding code points beyond what is
// needed to reject malformed lead/continuation bytes and overlong forms.
bool validUtf8(const std::string& s);

// Deterministic xorshift64* PRNG so fuzz failures are reproducible from seed.
class Rng {
public:
    // Deliberately an aggregate: an out-of-line constructor with no return
    // type is not parsed by mycl's top-level declaration parser.
    uint64_t s_;
    uint64_t next();
    uint32_t below(uint32_t n);
};

} // namespace robust
