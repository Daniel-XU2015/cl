// x64.h - hand-written x86-64 machine-code encoder (no external assembler).
// This is the backend instruction emitter for mycl's native code generator.
#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

enum class Reg : uint8_t {
    RAX = 0, RCX = 1, RDX = 2, RBX = 3, RSP = 4, RBP = 5, RSI = 6, RDI = 7,
    R8 = 8, R9 = 9, R10 = 10, R11 = 11, R12 = 12, R13 = 13, R14 = 14, R15 = 15,
    EAX = 0, ECX = 1, EDX = 2, EBX = 3, ESP = 4, EBP = 5, ESI = 6, EDI = 7
};

struct Reloc {
    size_t offset = 0;   // offset of the disp32 field in code
    std::string label;
    int addend = 0;      // disp = target - (offset + 4) + addend
    bool ripRelative = true;
};

class X64 {
public:
    // --- labels / fixups ---
    void mark(const std::string& label);           // bind label to current pos
    size_t pos() const;
    void bind(const std::string& label, size_t target);
    std::vector<uint8_t> link();                   // patch all relocations

    // --- raw ---
    void byte(uint8_t b);
    void bytes(const std::vector<uint8_t>& v);
    void align16();

    // --- mov ---
    void movRI(Reg reg, uint64_t imm);             // choose imm32/imm64 optimally
    void movRI64(Reg reg, uint64_t imm);           // REX.W B8+r imm64
    void movEI(Reg reg, uint32_t imm);             // B8+r imm32 (zero-extends)
    void movRR(Reg dst, Reg src);                  // mov r64, r64
    void movRM(Reg dst, Reg base, int32_t disp);   // mov r64, [base+disp]
    void movMR(Reg base, int32_t disp, Reg src);   // mov [base+disp], r64
    void leaRM(Reg dst, Reg base, int32_t disp);   // lea r64, [base+disp]
    void movRIP(Reg dst, const std::string& label, int addend = 0); // mov r64,[rip+label]
    void movRIPStore(const std::string& label, Reg src, int addend = 0);
    void leaRIP(Reg dst, const std::string& label, int addend = 0); // lea r64,[rip+label]

    // --- arithmetic / logic ---
    void addRI(Reg reg, int32_t imm);              // add r64, imm32 (sign-extended)
    void subRI(Reg reg, int32_t imm);
    void addRR(Reg dst, Reg src);
    void subRR(Reg dst, Reg src);
    void imulRR(Reg dst, Reg src);                 // imul r64, r/m64
    void xorRR(Reg dst, Reg src);
    void andRR(Reg dst, Reg src);
    void orRR(Reg dst, Reg src);
    void cmpRR(Reg a, Reg b);
    void testRR(Reg a, Reg b);
    void shlRI(Reg reg, uint8_t n);
    void shrRI(Reg reg, uint8_t n);
    void shlR(Reg reg);   // shl r64, cl
    void shrR(Reg reg);   // shr r64, cl
    void cqo();                                    // sign-extend rax into rdx
    void idivR(Reg reg);                           // idiv r/m64 (signed div)

    // --- stack ---
    void push(Reg reg);
    void pop(Reg reg);
    void pushImm32(uint32_t imm);

    // --- control flow ---
    void ret();
    void callLabel(const std::string& label);      // E8 rel32
    void callR(Reg reg);                            // FF D0+r: call through register
    void callIndirectRIP(const std::string& label, int addend = 0); // FF 15 [rip+label]
    void jmp(const std::string& label);
    void jcc(const std::string& cc, const std::string& label); // je/jne/jl/jge/...
    void setcc(Reg reg, const std::string& cc);    // set<cc> r8
    void movzxRR(Reg dst, Reg src8);               // movzx r32, r/m8
    void movByteRM(Reg dst8, Reg base, int32_t disp); // movzx r32/r8, byte [base+disp]
    void movByteMR(Reg base, int32_t disp, Reg src8); // mov byte [base+disp], r8
    void movWordRM(Reg dst, Reg base, int32_t disp);  // movzx r32, word [base+disp]
    void movWordMR(Reg base, int32_t disp, Reg src);  // mov word [base+disp], r16
    void movDwordRM(Reg dst, Reg base, int32_t disp); // mov r32, dword [base+disp]
    void movDwordMR(Reg base, int32_t disp, Reg src); // mov dword [base+disp], r32

    // Out-of-line on purpose: mycl's frontend does not expand #include, so
    // inline bodies in headers never enter the obj symbol table during
    // self-hosting and calls lower to unresolved stubs.
    const std::vector<uint8_t>& code() const;
    const std::vector<Reloc>& relocations() const;
    const std::unordered_map<std::string, size_t>& labels() const;

private:
    void rex(bool w, bool r, bool x, bool b);
    void modrm(uint8_t mod, uint8_t reg, uint8_t rm);
    void disp32(int32_t d);
    void rel32Field(const std::string& label, int addend, bool rip);
    static uint8_t low(Reg r);
    static bool high(Reg r);

    std::vector<uint8_t> code_;
    std::unordered_map<std::string, size_t> labels_;
    std::vector<Reloc> relocs_;
};
