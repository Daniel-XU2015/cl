// x64.cpp - x86-64 encoder implementation. All opcodes are emitted directly.
#include "x64.h"
#include "robust.h"
#include <cstring>
#include <limits>

// Out-of-line definitions for header-declared helpers. These must live in a
// .cpp so mycl's self-host frontend (which ignores #include) emits real obj
// symbols instead of unresolved stubs for X64_low/X64_high/X64_code/...
uint8_t X64::low(Reg r) { return (uint8_t)r & 7; }
bool X64::high(Reg r) { return (uint8_t)r >= 8; }
size_t X64::pos() const { return code_.size(); }
const std::vector<uint8_t>& X64::code() const { return code_; }
const std::vector<Reloc>& X64::relocations() const { return relocs_; }
const std::unordered_map<std::string, size_t>& X64::labels() const { return labels_; }

void X64::rex(bool w, bool r, bool x, bool b) {
    uint8_t v = 0x40 | (w ? 8 : 0) | (r ? 4 : 0) | (x ? 2 : 0) | (b ? 1 : 0);
    code_.push_back(v);
}
void X64::modrm(uint8_t mod, uint8_t reg, uint8_t rm) {
    code_.push_back((uint8_t)((mod << 6) | ((reg & 7) << 3) | (rm & 7)));
}
void X64::disp32(int32_t d) {
    uint32_t u = (uint32_t)d;
    for (int i = 0; i < 4; ++i) code_.push_back((uint8_t)(u >> (8 * i)));
}
void X64::byte(uint8_t b) { code_.push_back(b); }
void X64::bytes(const std::vector<uint8_t>& v) {
    code_.insert(code_.end(), v.begin(), v.end());
}
void X64::align16() {
    while (code_.size() % 16) code_.push_back(0x90); // nop
}

void X64::mark(const std::string& label) { labels_[label] = code_.size(); }
void X64::bind(const std::string& label, size_t target) { labels_[label] = target; }

void X64::rel32Field(const std::string& label, int addend, bool rip) {
    Reloc r;
    r.offset = code_.size();
    r.label = label;
    r.addend = addend;
    r.ripRelative = rip;
    relocs_.push_back(r);
    disp32(0);
}

std::vector<uint8_t> X64::link() {
    for (const auto& r : relocs_) {
        auto it = labels_.find(r.label);
        int64_t target = (it == labels_.end()) ? 0 : (int64_t)it->second;
        int64_t disp = target - (int64_t)(r.offset + 4) + r.addend;
        // Patch the four bytes already emitted at r.offset. Never append here:
        // rel32Field() reserved the slot when the instruction was encoded.
        uint32_t u = (uint32_t)disp;
        for (int i = 0; i < 4; ++i) code_[r.offset + i] = (uint8_t)(u >> (8 * i));
    }
    relocs_.clear();
    return code_;
}

// ---- mov ----
void X64::movRI(Reg reg, uint64_t imm) {
    const int64_t lo = (-2147483647 - 1);
    const int64_t hi = 2147483647;
    if ((int64_t)imm >= lo && (int64_t)imm <= hi) movRI64(reg, (uint64_t)(int64_t)imm);
    else movRI64(reg, imm);
}
void X64::movRI64(Reg reg, uint64_t imm) {
    rex(true, false, false, high(reg));
    code_.push_back((uint8_t)(0xB8 + low(reg)));
    for (int i = 0; i < 8; ++i) code_.push_back((uint8_t)(imm >> (8 * i)));
}
void X64::movEI(Reg reg, uint32_t imm) {
    uint8_t r = low(reg);
    if (high(reg)) rex(false, false, false, true);
    code_.push_back((uint8_t)(0xB8 + r));
    for (int i = 0; i < 4; ++i) code_.push_back((uint8_t)(imm >> (8 * i)));
}
void X64::movRR(Reg dst, Reg src) {          // 48 89 /r
    rex(true, high(src), false, high(dst));
    code_.push_back(0x89);
    modrm(3, low(src), low(dst));
}
void X64::movRM(Reg dst, Reg base, int32_t d) { // 48 8B /r
    rex(true, high(dst), false, high(base));
    code_.push_back(0x8B);
    uint8_t rm = low(base);
    if (d == 0 && rm != 5) { modrm(0, low(dst), rm); }
    else if (d >= -128 && d <= 127) { modrm(1, low(dst), rm); code_.push_back((uint8_t)(int8_t)d); }
    else { modrm(2, low(dst), rm); disp32(d); }
}
void X64::movMR(Reg base, int32_t d, Reg src) { // 48 89 /r
    rex(true, high(src), false, high(base));
    code_.push_back(0x89);
    uint8_t rm = low(base);
    if (d == 0 && rm != 5) { modrm(0, low(src), rm); }
    else if (d >= -128 && d <= 127) { modrm(1, low(src), rm); code_.push_back((uint8_t)(int8_t)d); }
    else { modrm(2, low(src), rm); disp32(d); }
}
void X64::leaRM(Reg dst, Reg base, int32_t d) { // 48 8D /r
    rex(true, high(dst), false, high(base));
    code_.push_back(0x8D);
    uint8_t rm = low(base);
    if (d == 0 && rm != 5) { modrm(0, low(dst), rm); }
    else if (d >= -128 && d <= 127) { modrm(1, low(dst), rm); code_.push_back((uint8_t)(int8_t)d); }
    else { modrm(2, low(dst), rm); disp32(d); }
}
void X64::movRIP(Reg dst, const std::string& label, int addend) { // 48 8B /r mod=00 rm=101
    rex(true, high(dst), false, false);
    code_.push_back(0x8B);
    modrm(0, low(dst), 5);
    rel32Field(label, addend, true);
}
void X64::movRIPStore(const std::string& label, Reg src, int addend) { // 48 89 /r
    rex(true, high(src), false, false);
    code_.push_back(0x89);
    modrm(0, low(src), 5);
    rel32Field(label, addend, true);
}
void X64::leaRIP(Reg dst, const std::string& label, int addend) { // 48 8D /r
    rex(true, high(dst), false, false);
    code_.push_back(0x8D);
    modrm(0, low(dst), 5);
    rel32Field(label, addend, true);
}

// ---- arithmetic ----
void X64::addRI(Reg reg, int32_t imm) {
    if (imm >= -128 && imm <= 127) {
        rex(true, false, false, high(reg));
        code_.push_back(0x83);
        modrm(3, 0, low(reg));
        code_.push_back((uint8_t)(int8_t)imm);
    } else {
        // 48 81 /0 imm32
        rex(true, false, false, high(reg));
        code_.push_back(0x81);
        modrm(3, 0, low(reg));
        disp32(imm);
    }
}
void X64::subRI(Reg reg, int32_t imm) {
    if (imm >= -128 && imm <= 127) {
        rex(true, false, false, high(reg));
        code_.push_back(0x83);
        modrm(3, 5, low(reg));
        code_.push_back((uint8_t)(int8_t)imm);
    } else {
        // 48 81 /5 imm32
        rex(true, false, false, high(reg));
        code_.push_back(0x81);
        modrm(3, 5, low(reg));
        disp32(imm);
    }
}
void X64::addRR(Reg dst, Reg src) { // 48 01 /r
    rex(true, high(src), false, high(dst));
    code_.push_back(0x01);
    modrm(3, low(src), low(dst));
}
void X64::subRR(Reg dst, Reg src) {
    rex(true, high(src), false, high(dst));
    code_.push_back(0x29);
    modrm(3, low(src), low(dst));
}
void X64::imulRR(Reg dst, Reg src) { // 48 0F AF /r
    rex(true, high(dst), false, high(src));
    code_.push_back(0x0F); code_.push_back(0xAF);
    modrm(3, low(dst), low(src));
}
void X64::xorRR(Reg dst, Reg src) {
    rex(true, high(src), false, high(dst));
    code_.push_back(0x31);
    modrm(3, low(src), low(dst));
}
void X64::andRR(Reg dst, Reg src) {
    rex(true, high(src), false, high(dst));
    code_.push_back(0x21);
    modrm(3, low(src), low(dst));
}
void X64::orRR(Reg dst, Reg src) {
    rex(true, high(src), false, high(dst));
    code_.push_back(0x09);
    modrm(3, low(src), low(dst));
}
void X64::cmpRR(Reg a, Reg b) { // cmp a, b  => 48 39 /r  (reg=b, rm=a)
    rex(true, high(b), false, high(a));
    code_.push_back(0x39);
    modrm(3, low(b), low(a));
}
void X64::testRR(Reg a, Reg b) {
    rex(true, high(b), false, high(a));
    code_.push_back(0x85);
    modrm(3, low(b), low(a));
}
void X64::shlRI(Reg reg, uint8_t n) {
    rex(true, false, false, high(reg));
    code_.push_back(0xC1);
    modrm(3, 4, low(reg));
    code_.push_back(n);
}
void X64::shrRI(Reg reg, uint8_t n) {
    rex(true, false, false, high(reg));
    code_.push_back(0xC1);
    modrm(3, 5, low(reg));
    code_.push_back(n);
}
void X64::shlR(Reg reg) {
    rex(true, false, false, high(reg));
    code_.push_back(0xD1);
    modrm(3, 4, low(reg));
}
void X64::shrR(Reg reg) {
    rex(true, false, false, high(reg));
    code_.push_back(0xD1);
    modrm(3, 5, low(reg));
}
void X64::cqo() { rex(true, false, false, false); code_.push_back(0x99); }
void X64::idivR(Reg reg) {
    rex(true, false, false, high(reg));
    code_.push_back(0xF7);
    modrm(3, 7, low(reg));
}

// ---- stack ----
void X64::push(Reg reg) {
    if (high(reg)) rex(false, false, false, true);
    code_.push_back((uint8_t)(0x50 + low(reg)));
}
void X64::pop(Reg reg) {
    if (high(reg)) rex(false, false, false, true);
    code_.push_back((uint8_t)(0x58 + low(reg)));
}
void X64::pushImm32(uint32_t imm) {
    code_.push_back(0x68);
    for (int i = 0; i < 4; ++i) code_.push_back((uint8_t)(imm >> (8 * i)));
}

// ---- control flow ----
void X64::ret() { code_.push_back(0xC3); }
void X64::callLabel(const std::string& label) {
    code_.push_back(0xE8);
    rel32Field(label, 0, true);
}
void X64::callR(Reg reg) {
    code_.push_back(0xFF);
    modrm(3, 2, low(reg)); // FF /2 = CALL r/m64
}
void X64::callIndirectRIP(const std::string& label, int addend) {
    code_.push_back(0xFF);
    modrm(0, 2, 5); // call qword ptr [rip+disp32]
    rel32Field(label, addend, true);
}
void X64::jmp(const std::string& label) {
    code_.push_back(0xE9);
    rel32Field(label, 0, true);
}
void X64::jcc(const std::string& cc, const std::string& label) {
    uint8_t code = 0;
    if (cc == "e" || cc == "z") code = 0x84;
    else if (cc == "ne" || cc == "nz") code = 0x85;
    else if (cc == "l") code = 0x8C;
    else if (cc == "ge") code = 0x8D;
    else if (cc == "le") code = 0x8E;
    else if (cc == "g") code = 0x8F;
    else if (cc == "b" || cc == "nae") code = 0x82;   // unsigned below
    else if (cc == "ae" || cc == "nb" || cc == "nc") code = 0x83; // unsigned above/equal
    else if (cc == "a" || cc == "nbe") code = 0x87;   // unsigned above
    else if (cc == "be" || cc == "na") code = 0x86;   // unsigned below/equal
    else code = 0x85; // default ne
    code_.push_back(0x0F); code_.push_back(code);
    rel32Field(label, 0, true);
}
void X64::setcc(Reg reg, const std::string& cc) {
    uint8_t code = 0;
    if (cc == "e" || cc == "z") code = 0x94;
    else if (cc == "ne") code = 0x95;
    else if (cc == "l") code = 0x9C;
    else if (cc == "ge") code = 0x9D;
    else if (cc == "le") code = 0x9E;
    else if (cc == "g") code = 0x9F;
    else if (cc == "b" || cc == "nae") code = 0x92;
    else if (cc == "ae" || cc == "nb" || cc == "nc") code = 0x93;
    else if (cc == "a" || cc == "nbe") code = 0x97;
    else if (cc == "be" || cc == "na") code = 0x96;
    else code = 0x95;
    rex(false, false, false, high(reg));
    code_.push_back(0x0F); code_.push_back(code);
    modrm(3, 0, low(reg));
}
void X64::movzxRR(Reg dst, Reg src8) {
    rex(false, high(dst), false, high(src8));
    code_.push_back(0x0F); code_.push_back(0xB6);
    modrm(3, low(dst), low(src8));
}
void X64::movByteRM(Reg dst8, Reg base, int32_t d) { // 0F B6 /r
    rex(false, high(dst8), false, high(base));
    code_.push_back(0x0F); code_.push_back(0xB6);
    uint8_t rm = low(base);
    if (d == 0 && rm != 5) { modrm(0, low(dst8), rm); }
    else if (d >= -128 && d <= 127) { modrm(1, low(dst8), rm); code_.push_back((uint8_t)(int8_t)d); }
    else { modrm(2, low(dst8), rm); disp32(d); }
}
void X64::movByteMR(Reg base, int32_t d, Reg src8) { // 88 /r
    rex(false, high(src8), false, high(base));
    code_.push_back(0x88);
    uint8_t rm = low(base);
    bool sib = (rm == 4); // RSP/R12 require a SIB byte in ModRM memory form
    if (d == 0 && rm != 5) {
        modrm(0, low(src8), rm);
        if (sib) code_.push_back(0x24);
    } else if (d >= -128 && d <= 127) {
        modrm(1, low(src8), rm);
        if (sib) code_.push_back(0x24);
        code_.push_back((uint8_t)(int8_t)d);
    } else {
        modrm(2, low(src8), rm);
        if (sib) code_.push_back(0x24);
        disp32(d);
    }
}
void X64::movWordRM(Reg dst, Reg base, int32_t d) { // 0F B7 /r  movzx r32, word [base+disp]
    code_.push_back(0x0F); code_.push_back(0xB7);
    uint8_t rm = low(base);
    bool sib = (rm == 4);
    if (d == 0 && rm != 5) { modrm(0, low(dst), rm); if (sib) code_.push_back(0x24); }
    else if (d >= -128 && d <= 127) { modrm(1, low(dst), rm); if (sib) code_.push_back(0x24); code_.push_back((uint8_t)(int8_t)d); }
    else { modrm(2, low(dst), rm); if (sib) code_.push_back(0x24); disp32(d); }
}
void X64::movWordMR(Reg base, int32_t d, Reg src) { // 66 89 /r  mov word [base+disp], r16
    code_.push_back(0x66);
    rex(false, high(src), false, high(base));
    code_.push_back(0x89);
    uint8_t rm = low(base);
    bool sib = (rm == 4);
    if (d == 0 && rm != 5) { modrm(0, low(src), rm); if (sib) code_.push_back(0x24); }
    else if (d >= -128 && d <= 127) { modrm(1, low(src), rm); if (sib) code_.push_back(0x24); code_.push_back((uint8_t)(int8_t)d); }
    else { modrm(2, low(src), rm); if (sib) code_.push_back(0x24); disp32(d); }
}
void X64::movDwordRM(Reg dst, Reg base, int32_t d) { // 8B /r  mov r32, dword [base+disp]
    rex(false, high(dst), false, high(base));
    code_.push_back(0x8B);
    uint8_t rm = low(base);
    bool sib = (rm == 4);
    if (d == 0 && rm != 5) { modrm(0, low(dst), rm); if (sib) code_.push_back(0x24); }
    else if (d >= -128 && d <= 127) { modrm(1, low(dst), rm); if (sib) code_.push_back(0x24); code_.push_back((uint8_t)(int8_t)d); }
    else { modrm(2, low(dst), rm); if (sib) code_.push_back(0x24); disp32(d); }
}
void X64::movDwordMR(Reg base, int32_t d, Reg src) { // 89 /r  mov dword [base+disp], r32
    rex(false, high(src), false, high(base));
    code_.push_back(0x89);
    uint8_t rm = low(base);
    bool sib = (rm == 4);
    if (d == 0 && rm != 5) { modrm(0, low(src), rm); if (sib) code_.push_back(0x24); }
    else if (d >= -128 && d <= 127) { modrm(1, low(src), rm); if (sib) code_.push_back(0x24); code_.push_back((uint8_t)(int8_t)d); }
    else { modrm(2, low(src), rm); if (sib) code_.push_back(0x24); disp32(d); }
}
