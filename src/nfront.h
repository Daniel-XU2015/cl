// nfront.h - mycl's native C/C++ front end (no external compiler).
// Grows toward self-hosting: C/C++ core -> AST -> X64 encoder.
// v1.9 adds a deliberately small but real subset for pointers, arrays,
// structs/classes, templates, references, strings/global data, exceptions,
// STL helpers, modules and coroutine syntax.
#pragma once
#include "x64.h"
#include "pegen.h"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// ---------------- diagnostics ----------------
enum class DiagMode { Plain, Caret, Json };
struct DiagResult {
    std::string message;   // human-readable, may be multi-line (caret mode)
    std::string json;      // JSON object (json mode)
};

// ---------------- AST ----------------
struct Expr;
using ExprPtr = std::unique_ptr<Expr>;

struct Expr {
    enum class Kind {
        Num, Str, Var, Global, Unary, Binary, Call, Logical, Assign,
        AddrOf, Deref, Index, Member, MemberCall, BuiltinCall, Conditional,
        InitList, Lambda, New, Delete
    } kind = Kind::Num;

    int64_t num = 0;                 // Num
    std::string name;                // Var / Call / Assign / Member name
    std::string text;                // Str decoded text
    std::string label;               // Str / Global data label
    std::string op;                  // Binary / Unary / Logical / Member access
    std::string castType;            // C-style / named cast target type
    ExprPtr lhs, rhs;                // Binary operands / Unary operand / Index base
    ExprPtr expr;                    // Assign rhs / Deref operand / lambda call target
    ExprPtr placement;               // New: placement-new buffer address (optional)
    std::vector<ExprPtr> args;       // Call / MemberCall arguments
    // Lambda: captured source expressions plus the field names they initialize.
    // name  = generated call helper label
    // label = closure handle type name
    std::vector<ExprPtr> captures;
    std::vector<std::string> captureNames;
    std::vector<int> captureByRef;   // 1 when the closure field stores an address
    int line = 0;
};

struct Stmt;
using StmtPtr = std::unique_ptr<Stmt>;

struct Stmt {
    enum class Kind {
        Decl, Assign, Return, ExprStmt, If, While, DoWhile, For,
        Break, Continue, Block, Try, Throw
    } kind = Kind::ExprStmt;

    std::string name;                // Decl / catch binding
    std::string typeName;            // Decl type
    int arrayLen = 0;                // Decl array length
    bool isRef = false;              // Decl reference
    bool isPtr = false;              // Decl pointer
    ExprPtr expr;                    // init / assign / condition / throw value
    bool braceInit = false;          // Decl initialized by { ... }
    std::vector<ExprPtr> initList;   // brace initializer elements
    ExprPtr inc;                     // For increment
    StmtPtr thenS, elseS, body;      // If / loops / Try body
    StmtPtr initS;                   // For initializer
    std::vector<StmtPtr> stmts;      // Block
    bool isSeh = false;              // Try: __try/__except (vs C++ try/catch)
    int line = 0;
};

struct Function {
    std::string name;                // source-level name
    std::string label;               // emitted symbol (mangled for methods)
    std::vector<std::string> params;
    std::vector<std::string> paramTypes;  // declared types, needed for T& member lookup
    std::vector<int> paramFuncPtr;   // 1 for function-pointer parameters
    StmtPtr body;
    std::string className;           // non-empty for member functions
    bool variadic = false;           // template<typename... Ts> parameter pack
};

// ---------------- Program / Parser ----------------
class NFront {
public:
    // Tokenizes + parses all top-level declarations. Fills err on failure.
    // requireMain=false allows library-style TUs with no main (for multi-TU link).
    bool parse(const std::string& src, std::string& err, bool requireMain = true);

    // Emits all functions into `as`. "main" is always emitted first so the
    // PE entry RVA 0x1000 lands on main.
    bool emit(X64& as, std::string& err);

    // Kept out-of-line so self-hosting emits NFront_* symbols; inline bodies
    // in headers are invisible to mycl's frontend (no #include expansion).
    size_t functionCount() const;

    // Formats the last error (err after parse()/emit() returned false) using
    // the requested diagnostic style. `input` is the source path for context.
    DiagResult diagnostic(DiagMode mode, const std::string& input) const;

    // Static data destined for .rdata. dataLabels are byte offsets inside
    // rdata(); dataFixups are 8-byte pointer slots that need the resolved
    // RVA of another label patched by the PE builder.
    const std::vector<uint8_t>& rdata() const;
    const std::vector<std::pair<std::string, uint32_t>>& dataLabels() const;
    const std::vector<std::pair<uint32_t, std::string>>& dataFixups() const;
    bool usesHeap() const;
    // __try/__except regions for table-driven SEH (.pdata/.xdata generation).
    const std::vector<SehFunction>& sehFunctions() const;
    bool hasSeh() const;

private:
    struct Tok {
        std::string text;
        int line = 0;
        int col = 1;
        bool ident = false;
        bool number = false;
        bool str = false;
        bool chr = false;
    };

    struct MemberDef {
        std::string name;
        std::string typeName;
        int offset = 0;       // slot index (flat model) when owner is not abiPacked
        int byteOffset = -1;  // real C ABI byte offset when owner is abiPacked
        int byteSize = 8;     // real byte width of this member (for narrow stores)
        bool isArray = false;
        int arrayLen = 0;
        // Folded C++11 default member initializer. Plain values keep
        // MemberDef copyable inside StructDef vectors.
        bool hasDefault = false;
        bool defaultIsStr = false;
        std::string defaultText;
        int64_t defaultNum = 0;
    };

    struct StructDef {
        std::string name;
        std::vector<MemberDef> members;
        bool abiPacked = false;      // struct alignas(1): use real C ABI byte layout
        int totalBytes = 0;          // sizeof for abiPacked structs
    };

    enum class GlobalKind { Scalar, Array, Pointer };
    struct GlobalDef {
        std::string name;
        std::string label;
        std::string typeName;
        GlobalKind kind = GlobalKind::Scalar;
        int byteSize = 0;                // sizeof for arrays/string globals
    };

    struct LocalInfo {
        std::string name;
        int slot = 0;
        int slots = 1;
        int elemSize = 8;
        std::string typeName = "int";
        bool isRef = false;
        bool isPtr = false;
        bool isArray = false;
        bool isStruct = false;
        bool isContainer = false; // std::vector / string / unique_ptr / unordered_map
        bool isFuncPtr = false;   // call target is an indirect function pointer
    };

    struct LoopCtx { std::string breakL, continueL; };

    std::vector<Tok> toks_;
    std::vector<std::string> sourceLines_;  // for caret diagnostics
    size_t pos_ = 0;
    std::vector<Function> funcs_;
    std::vector<StructDef> structs_;
    std::vector<GlobalDef> globals_;
    std::vector<uint8_t> rdata_;
    std::vector<std::pair<std::string, uint32_t>> dataLabels_;
    std::vector<std::pair<uint32_t, std::string>> dataFixups_;
    std::vector<SehFunction> sehFunctions_; // collected during emit()
    int currentSehFunc_ = -1;               // index into sehFunctions_ while emitting a function
    std::unordered_map<std::string, std::string> stringLabels_;
    std::unordered_map<std::string, std::string> typeAliases_;
    std::unordered_map<std::string, int> funcPtrTypedefs_; // typedef int (*FP)(...)
    std::unordered_map<std::string, std::string> namespaceAliases_;
    std::string lastStructVar_;            // declarator after a local struct body
    std::unordered_map<std::string, int> parseLocalSizes_;  // parse-time sizeof data
    std::unordered_map<std::string, std::string> parseLocalTypes_; // decltype(x) resolution
    std::unordered_map<std::string, int> parseArrayLens_;         // raw-array range-for lengths
    std::unordered_map<std::string, int> arrayRowLen_;            // multi-dim innermost stride
    std::vector<std::string> usingNamespaces_;
    std::vector<std::string> namespaceStack_;
    std::string unitPrefix_;               // per-translation-unit internal-linkage prefix
    std::vector<std::string> templateTypeNames_;
    std::unordered_map<std::string, int> templateValues_;  // non-type params/defaults
    std::unordered_map<std::string, int> constValues_;     // enum enumerators
    int rangeForCounter_ = 0;
    int lambdaCounter_ = 0;
    int templatePackCount_ = 1; // sizeof...(pack) arity (set at call sites)
    bool templateIsVariadic_ = false; // current template has typename.../class... pack
    std::string packSizeLabel_;      // rdata slot holding current pack arity
    std::unordered_map<std::string, std::string> ptrDynamicType_; // B* p = &d -> p:D
    bool usesHeap_ = false;
    std::string err_;
    int errTok_ = -1;              // exact token that triggered err_
    std::string currentClass_;

    // per-function state during emit
    std::vector<LocalInfo> locals_;
    int slotCount_ = 0;
    int labelId_ = 0;
    int ehFlagSlot_ = -1;
    int ehValueSlot_ = -1;
    std::vector<std::string> tryStack_;
    std::vector<LoopCtx> loops_;

    // token helpers
    const Tok* peek(size_t n = 0) const;
    bool at(const char* s) const;
    bool atIdent(const char* s) const;
    bool take(const char* s);
    bool takeIdent(const char* s);
    bool expect(const char* s);
    void fail(const std::string& msg);

    // type/data helpers
    bool isBuiltinType(const Tok* t) const;
    bool isKnownTypeName(const std::string& name) const;
    bool isTypeStart() const;
    std::string canonicalTypeName(const std::string& name) const;
    std::string baseTypeName(const std::string& name) const;
    bool isContainerType(const std::string& name) const;
    std::string parseQualifiedName();
    std::string parseTypeName();
    void consumeTemplateArgs();
    // Consume MSVC declaration decorators (__declspec(...), __cdecl, ...) that
    // the pure front end otherwise rejects because they are keyword tokens.
    void skipMsvcDecorators();
    // Consume pointer/reference declarator tokens: * & && (rvalue reference).
    // Returns true if any were consumed.
    bool consumePtrRef();
    char exprCoarseCode(const Expr* e) const; // ctor overload resolution
    void skipStatementToSemicolon();
    std::string decodeString(const std::string& raw) const;
    std::string addStringLiteral(const std::string& text);
    uint32_t addRdataBytes(const std::vector<uint8_t>& bytes, bool align8);
    void addDataLabel(const std::string& label, uint32_t offset);
    void addDataFixup(uint32_t offset, const std::string& label);
    const GlobalDef* findGlobal(const std::string& name) const;
    const StructDef* findStruct(const std::string& name) const;
    int memberOffset(const std::string& typeName, const std::string& member) const;
    // Returns the member definition when it belongs to an abiPacked struct
    // with a real byte offset; null otherwise (use the flat slot model).
    const MemberDef* abiMember(const std::string& typeName, const std::string& member) const;
    int memberByteOffset(const std::string& typeName, const std::string& member) const;
    int memberByteSize(const std::string& typeName, const std::string& member) const;
    int abiMemberWidth(const Expr* e) const;  // 0 if not an abiPacked member, else byte width
    int abiByteSizeOfElement(const std::string& typeName) const;
    const MemberDef* findMember(const Expr* e) const;
    int memberCount(const std::string& typeName) const;
    int slotsForType(const std::string& typeName) const;
    int structSlots(const std::string& typeName) const;
    int elemScale(const Expr* e) const;
    int sizeOfType(const std::string& typeName) const;   // sizeof(T), in bytes
    int sizeOfExpr(const Expr* e) const;                 // sizeof(expr)
    int abiByteSize(const std::string& typeName) const;  // real ABI byte width for packed structs
    int abiAlignOf(const std::string& typeName) const;   // natural alignment (<= 8)

    // parser
    bool parseProgram();
    bool parseNamespace();
    bool parseUsingOrAlias();
    bool parseTemplatePrefix();
    bool parseEnum();
    bool parseStructOrClass();
    bool parseGlobalAfterType(const std::string& typeName, bool isPtr, bool isRef,
                              const std::string& nameOverride = std::string());
    bool parseFunctionAfterType(const std::string& typeName, const std::string& sourceName,
                                const std::string& className, bool isMethod);
    StmtPtr parseBlock();
    StmtPtr parseStatement();
    StmtPtr parseSwitch();
    StmtPtr parseCaseBody();
    StmtPtr parseIf();
    StmtPtr parseWhile();
    StmtPtr parseDoWhile();
    StmtPtr parseFor();
    StmtPtr parseReturn();
    StmtPtr parseTry(bool seh);
    StmtPtr parseThrow();
    StmtPtr parseDeclOrExpr();
    ExprPtr parseExpression();
    ExprPtr parseAssignment();
    ExprPtr parseLogicalOr();
    ExprPtr parseShift();
    ExprPtr parseBitOr();
    ExprPtr parseBitXor();
    ExprPtr parseBitAnd();
    ExprPtr parseLogicalAnd();
    ExprPtr parseEquality();
    ExprPtr parseRelational();
    ExprPtr parseAdditive();
    ExprPtr parseMultiplicative();
    ExprPtr parseUnary();
    ExprPtr parsePostfix();
    ExprPtr parsePrimary();
    ExprPtr parseLambda();
    void rewriteLambdaThis(Stmt* s, const std::string& outerClass,
                           const std::string& thisField,
                           const std::vector<std::string>& shadows);
    void rewriteLambdaThisExpr(Expr* e, const std::string& outerClass,
                               const std::string& thisField,
                               const std::vector<std::string>& shadows);

    // emitter helpers
    int slotOf(const std::string& name) const;
    const LocalInfo* localInfo(int slot) const;
    bool declareLocal(const std::string& name, int slots, const std::string& typeName,
                      int elemSize, bool isRef, bool isPtr, bool isArray, bool isStruct,
                      bool isContainer = false);
    int declareSlot(const std::string& name, const std::string& typeName = "int",
                    int slots = 1, int elemSize = 8, bool isPtr = false,
                    bool isArray = false, bool isStruct = false,
                    bool isContainer = false);
    void emitAddr(X64& as, const Expr& e);
    void emitExpr(X64& as, const Expr& e);
    void emitAssign(X64& as, const Expr& e);
    void emitCall(X64& as, const Expr& e);
    void emitLambdaExpr(X64& as, const Expr& e);
    void emitMemberCall(X64& as, const Expr& e);
    bool exprIsStringLike(const Expr& e) const;
    void emitStringCompare(X64& as, const Expr& e);
    void emitStringConcat(X64& as, const Expr* lhs, const Expr* rhs);
    void emitBuiltin(X64& as, const Expr& e, const std::string& nameOverride = std::string());
    void emitHeapAlloc(X64& as, uint32_t bytes);
    void emitHeapFree(X64& as, const Expr* ptr);
    void emitStmt(X64& as, const Stmt& s, const std::string& endLabel);
    bool emitFunction(X64& as, const Function& fn, const std::string& label, std::string& err);
    std::string resolveFunctionLabel(const std::string& name) const;
};
