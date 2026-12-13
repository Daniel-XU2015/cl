# cl — a self-hosted C/C++ compiler with an MSVC-compatible driver

[English](#english) · [中文](#中文)

---

<a name="english"></a>
## English

**cl** (project name *mycl*) is a from-scratch C/C++ compiler written in C++.
It ships an `cl.exe`-compatible command-line driver and a **pure native
x64 / PE / COFF backend** — at runtime it needs **no** `cl.exe`, `gcc`, or
`clang`. It directly emits machine code, relocatable COFF objects, PE32+
executables/DLLs and kernel-mode `.sys` images.

> Current version: **1.15.0**. Windows x64 only.
> This is an educational / experimental compiler: it implements a broad,
> useful subset of C++ rather than the full standard (see [Language support](#language-support)).

### Highlights

- **No external compiler at runtime.** Own tokenizer, C/C++ front end, x64
  encoder, PE/COFF writer, linker, and a small CRT/Win32 import layer.
- **`cl`-compatible driver.** Accepts both `/` and `-` option prefixes,
  case-insensitive option names, and maps classic MSVC flags
  (`/c /Fe /Fo /Zs /std /EH /MD /MT /W /O /I /D /link /out ...`) to its own
  backend. A built-in preprocessor handles `#define/#undef/#if/#ifdef/#else/
  #endif`, object-like and function-like macros, and quoted local headers.
- **Real C++ subset.** Pointers, arrays, structs/classes, references,
  templates, lambdas/closures, constructors and overloads, copy/move,
  `new`/`delete`, `enum class`, virtual dispatch, STL-like containers,
  structured bindings, concepts and more.
- **Tooling built in.** Multi-TU linking, `nmake`-style `-make`, PDB/CodeView
  debug info, `dumpbin`-like PE inspection (`-k` kernel compliance check),
  WDM/KMDF driver builds, SEH, a fuzzing mode, and a self-hosting loop.
- **No bundled SDK/WDK headers.** Microsoft WDK and Windows SDK headers are not
  redistributed here. Install Windows Kits 10 (WDK + SDK) and let the driver
  auto-detect it, or provide include paths via `-I`/`INCLUDE`.

### Quick start

```bat
:: 1. Host bootstrap (needs MSVC cl.exe once, only to build the compiler)
build.bat

:: 2. Compile a C/C++ file
mycl.exe samples\native_return.c -o app.exe
app.exe

:: 3. MSVC-style flags work too
mycl.exe /O2 /std:c++17 samples\mini_demo.cpp /Fe:demo.exe

:: 3b. cl-style command with macros, local headers and /link
mycl.exe /nologo /std:c++17 /EHsc /DUSE_TEN -I samples\probe ^
  samples\probe\p_pp_cl.cpp /link /subsystem:console /entry:main /out:pp.exe

:: 4. Kernel-mode driver sample
mycl.exe -sys -gs -seh -wdm samples\wdm_minimal.cpp -o wdm_minimal.sys
mycl.exe -k wdm_minimal.sys        :: compliance check

:: 5. Full cl-style driver command (shim WDK headers, no WDK install required)
mycl.exe /nologo /kernel /W4 /WX /GS /EHa samples\wdm_template.c ^
  /link /subsystem:native /entry:DriverEntry /out:wdm_template.sys
mycl.exe -k wdm_template.sys

:: 6. Kernel log test (DbgPrint("Hello Ring 0"))
mycl.exe /nologo /kernel /W4 /WX /GS /EHa samples\wdm_dbgbprint.c ^
  /link /subsystem:native /entry:DriverEntry /out:wdm_dbgbprint.sys
mycl.exe -k wdm_dbgbprint.sys

:: 7. One-command output matrix: .exe / .dll / .sys
mycl.exe -make -f Makefile.self all_outputs

:: 8. Concrete project acceptance (7 checks)
mycl.exe -make -f Makefile.self accept
```

The concrete acceptance project lives in `acceptance/msvc_full`. It builds
`accept.exe`, `accept.dll`, and `accept.sys` with cl-style commands, runs the
executable, checks the driver with `-k` and `-dumpbin -all`, and verifies the
`ntoskrnl.exe!DbgPrint` import for `DbgPrint("Hello Ring 0")`.

Driver source using `<ntddk.h>`, `<ntifs.h>` or `<wdm.h>` is compiled against
mycl's built-in WDK shim; a full WDK/SDK install is not required for that path.
Raw WDK SDK headers and KMDF class-extension libraries still require Windows
Kits 10, supplied through `-I`/`INCLUDE`.

### Self-hosting

```bat
:: Compile mycl with itself -> mycl_boot.exe
mycl.exe -make -f Makefile.self self
```

The compiler can compile itself once (generation 1). Multi-generation
self-hosting and generation-2 fixed-point detection are not shipped.

### Verification

| Suite | Result |
|-------|--------|
| C++ feature audit (49 probes) | 43 pass, 0 build failures, 0 crashes |
| Functional regression | 28 / 28 |
| `cl` alias regression | 52 / 52 |
| Kernel driver compliance (`-k`) | 8 / 8 |

Run them yourself:

```powershell
powershell -ExecutionPolicy Bypass -File audit\run.ps1
powershell -ExecutionPolicy Bypass -File regress_full.ps1
powershell -ExecutionPolicy Bypass -File regress_cl.ps1
```

### Language support

Supported (subset): scalar types, pointers, one- and multi-dimensional arrays,
structs/classes, inheritance, references and rvalue references, `constexpr`,
`decltype`, templates and partial specializations, variadic templates (parsed),
concepts/`requires`, lambdas and init-capture, constructors / destructor /
operator overloads, copy and move semantics, `new`/`delete`/`new[]`,
`enum`/`enum class`, unions, bit-fields, static members, nested classes,
virtual functions (flow-sensitive dispatch), exception syntax, range-for (over
containers and raw arrays), `auto`, structured bindings, `typedef`/`using`,
and STL-like `string`/`vector`/`unordered_map`/`unique_ptr` helpers.

Partially supported / known gaps: full template instantiation for variadic
packs and fold expressions, delegating and inherited constructors,
placement `new`, `typeid().name()`, and cross-frame exception unwinding.
See [`AUDIT_GAPS.md`](AUDIT_GAPS.md) for the detailed, up-to-date list.

### Repository layout

| Path | Purpose |
|------|---------|
| `src/` | Compiler sources (front end, x64 encoder, PE/COFF, driver, tools) |
| `audit/` | 49 single-feature C++ probes + runner |
| `samples/` | C/C++ samples, WDM/KMDF driver samples, example Makefile |
| `regress_*.ps1` | Regression suites |
| `Makefile.self`, `build.bat` | Host bootstrap and self-hosting build |
| `AUDIT_GAPS.md` | Capability audit and known limitations |

Microsoft SDK/WDK headers are not bundled; install Windows Kits 10 or provide
the include paths yourself.

### License

MIT — see [LICENSE](LICENSE).

---

<a name="中文"></a>
## 中文

**cl**（项目名 *mycl*）是一个用 C++ 从零编写的 C/C++ 编译器。它提供兼容
`cl.exe` 的命令行驱动，以及**纯自研 x64 / PE / COFF 后端**——运行时**不依赖**
`cl.exe`、`gcc` 或 `clang`，直接生成机器码、可重定位 COFF 对象、PE32+
可执行程序/DLL 以及内核态 `.sys` 驱动。

> 当前版本 **1.15.0**，仅支持 Windows x64。
> 这是一个教学/实验性质的编译器：实现了广泛而实用的 C++ 子集，而非完整标准
> （见 [语言支持](#语言支持-1)）。

### 特性

- **运行时零外部编译器依赖**：自带词法分析、C/C++ 前端、x64 编码器、PE/COFF
  生成器、链接器，以及精简的 CRT/Win32 导入层。
- **`cl` 兼容驱动**：`/` 与 `-` 前缀均可、选项名大小写不敏感，并映射经典 MSVC
  参数（`/c /Fe /Fo /Zs /std /EH /MD /MT /W /O /I /D` 等）。
- **真实可用的 C++ 子集**：指针、数组、结构体/类、引用、模板、lambda/闭包、
  构造与重载、拷贝/移动、`new`/`delete`、`enum class`、虚派发、STL 风格容器、
  结构化绑定、concepts 等。
- **内置工具链**：多 TU 链接、`nmake` 风格 `-make`、PDB/CodeView 调试信息、
  类 `dumpbin` 的 PE 检查（`-k` 内核合规检查）、WDM/KMDF 驱动构建、SEH、
  模糊测试模式与自举循环。
- **不附带 SDK/WDK 头文件**：本仓库不分发 Microsoft WDK/Windows SDK 头文件。
  构建驱动前请安装 Windows Kits 10（WDK/SDK），让工具链自动探测，或通过
  `-I`/`INCLUDE` 提供头文件路径。

### 快速开始

```bat
:: 1. 宿主自举（仅需一次 MSVC cl.exe 来构建编译器本身）
build.bat

:: 2. 编译 C/C++ 文件
mycl.exe samples\native_return.c -o app.exe
app.exe

:: 3. MSVC 风格参数同样可用
mycl.exe /O2 /std:c++17 samples\mini_demo.cpp /Fe:demo.exe

:: 3b. cl 风格宏、本地头文件与 /link
mycl.exe /nologo /std:c++17 /EHsc /DUSE_TEN -I samples\probe ^
  samples\probe\p_pp_cl.cpp /link /subsystem:console /entry:main /out:pp.exe

:: 4. 内核驱动样例
mycl.exe -sys -gs -seh -wdm samples\wdm_minimal.cpp -o wdm_minimal.sys
mycl.exe -k wdm_minimal.sys        :: 合规检查

:: 5. 完整 cl 风格驱动命令（使用内置 WDK shim，无需安装 WDK）
mycl.exe /nologo /kernel /W4 /WX /GS /EHa samples\wdm_template.c ^
  /link /subsystem:native /entry:DriverEntry /out:wdm_template.sys
mycl.exe -k wdm_template.sys

:: 6. 内核日志测试（DbgPrint("Hello Ring 0")）
mycl.exe /nologo /kernel /W4 /WX /GS /EHa samples\wdm_dbgbprint.c ^
  /link /subsystem:native /entry:DriverEntry /out:wdm_dbgbprint.sys
mycl.exe -k wdm_dbgbprint.sys

:: 7. 一键构建三种产物：.exe / .dll / .sys
mycl.exe -make -f Makefile.self all_outputs

:: 8. 具体工程验收（7 项检查）
mycl.exe -make -f Makefile.self accept
```

具体验收工程位于 `acceptance/msvc_full`。它使用 cl 风格命令构建
`accept.exe`、`accept.dll`、`accept.sys`，运行 exe，用 `-k` 和
`-dumpbin -all` 检查驱动，并验证 `DbgPrint("Hello Ring 0")` 对应的
`ntoskrnl.exe!DbgPrint` 导入。

包含 `<ntddk.h>`、`<ntifs.h>` 或 `<wdm.h>` 的驱动源码使用 mycl 内置 WDK shim，
这条路径不需要安装完整 WDK。使用原始 WDK SDK 头文件或 KMDF class extension
库时仍需要 Windows Kits 10，并通过 `-I`/`INCLUDE` 提供路径。

### 自举

```bat
mycl.exe -make -f Makefile.self self
```

编译器可以编译自身一次（第 1 代）。多代自举与 generation-2 固定点检测不随
本版本发布。

### 验证

| 测试集 | 结果 |
|--------|------|
| C++ 特性审计（49 个探针）| 43 通过，0 编译失败，0 崩溃 |
| 功能回归 | 28 / 28 |
| `cl` 参数回归 | 52 / 52 |
| 内核驱动合规（`-k`）| 8 / 8 |

```powershell
powershell -ExecutionPolicy Bypass -File audit\run.ps1
powershell -ExecutionPolicy Bypass -File regress_full.ps1
powershell -ExecutionPolicy Bypass -File regress_cl.ps1
```

### 语言支持

<a name="语言支持-1"></a>

已支持（子集）：标量类型、指针、一维/多维数组、结构体/类、继承、引用与右值引用、
`constexpr`、`decltype`、模板与偏特化、变参模板（语法层面）、concepts/`requires`、
lambda 与 init-capture、构造/析构/运算符重载、拷贝与移动语义、`new`/`delete`/`new[]`、
`enum`/`enum class`、联合体、位域、静态成员、嵌套类、虚函数（流敏感派发）、
异常语法、range-for（容器与原生数组）、`auto`、结构化绑定、`typedef`/`using`，
以及 STL 风格的 `string`/`vector`/`unordered_map`/`unique_ptr` 辅助实现。

部分支持 / 已知缺口：变参包与折叠表达式的完整模板实例化、委托构造与继承构造、
placement `new`、`typeid().name()`、跨帧异常展开。详见 [`AUDIT_GAPS.md`](AUDIT_GAPS.md)。

### 目录结构

| 路径 | 用途 |
|------|------|
| `src/` | 编译器源码（前端、x64 编码、PE/COFF、驱动、工具）|
| `audit/` | 49 个单特性 C++ 探针及运行脚本 |
| `samples/` | C/C++ 样例、WDM/KMDF 驱动样例、示例 Makefile |
| `regress_*.ps1` | 回归测试集 |
| `Makefile.self`、`build.bat` | 宿主自举与自用构建 |
| `AUDIT_GAPS.md` | 能力审计与已知限制 |

本仓库不附带 Microsoft SDK/WDK 头文件；请安装 Windows Kits 10 或自行提供
头文件搜索路径。

### 许可证

MIT — 见 [LICENSE](LICENSE)。
