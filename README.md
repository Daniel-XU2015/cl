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
- **Real C ABI for plain structs.** Members, arrays, `sizeof`, brace/default
  initialization and narrow loads/stores use byte offsets and real widths.
  C++ classes with methods/inheritance keep mycl's compatibility object model.
- **Kernel safety checks.** User-mode DLL/CRT imports are rejected at compile
  and link time; `-k` also rejects user-mode imports in an existing `.sys`.
- **MSVC/WDK tool-name compatibility surface.** `cl.exe`, `link.exe`,
  `lib.exe`, `dumpbin.exe` and `editbin.exe` dispatch to mycl; the remaining
  requested tools and PDB DLL names are explicit compatibility stubs.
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

For `<ntddk.h>`, `<ntifs.h>` and `<wdm.h>`, mycl first searches the source
directory, then `-I` directories and the current directory. A local header with
that name is used instead of the built-in shim. If none is found, mycl's WDK
shim is used; a full WDK/SDK install is not required for that path. Raw WDK SDK
headers and KMDF class-extension libraries still require Windows Kits 10,
supplied through `-I`/`INCLUDE`.

Plain C structs use real byte layout, so WDK structures such as
`UNICODE_STRING` are laid out as `Length@0`, `MaximumLength@2`, `Buffer@8`
with `sizeof == 16`. User-mode imports such as `KERNEL32.dll` or `msvcrt.dll`
make a driver build fail with a `driver safety` diagnostic, and `-k` marks
such an image `NON-COMPLIANT`.

### MSVC/WDK toolchain aliases

Build the compatibility tool directory (requires MSVC once to rebuild mycl):

```powershell
powershell -ExecutionPolicy Bypass -File tools\build_toolchain.ps1
```

The directory `toolchain\msvc-compat` contains the requested tool names:

```text
cl.exe link.exe lib.exe dumpbin.exe editbin.exe
rc.exe mt.exe ml.exe ml64.exe midl.exe bscmake.exe
c1.dll c1xx.dll c2.dll mspdb140.dll mspdbcore.dll mspdbcmf.dll
```

Use the implemented tools from that directory:

```bat
:: 1. Compile a kernel object with cl.exe
toolchain\msvc-compat\cl.exe /nologo /kernel /c samples\wdm_dbgbprint.c /Fo:wdm.obj

:: 2. Link it with link.exe
toolchain\msvc-compat\link.exe /SUBSYSTEM:NATIVE /OUT:wdm.sys wdm.obj

:: 3. Check the driver with dumpbin.exe
toolchain\msvc-compat\dumpbin.exe -k wdm.sys

:: 4. Build a static library and link it
toolchain\msvc-compat\cl.exe /nologo /c util.c /Fo:util.obj
toolchain\msvc-compat\lib.exe /OUT:util.lib util.obj
toolchain\msvc-compat\link.exe /OUT:app.exe main.obj util.lib
```

`cl.exe` accepts the normal mycl/MSVC-style options and dispatches `.rc`,
`.asm`, `.idl`, `.manifest` and `.sbr` inputs to the matching tool. `link.exe`
maps `/OUT:` and `/SUBSYSTEM:NATIVE`; other Microsoft linker-only options are
accepted but ignored. `lib.exe` writes a mycl static archive that `link.exe`
can expand. `dumpbin.exe` forwards to mycl's PE/COFF/PDB/CodeView inspection,
and `editbin.exe` maps `/RELEASE` and `/CHECKSUM` to PE checksum update.

The secondary tools are implemented as usable mycl subsets:

```bat
rc /Fo:app.res app.rc
mt -manifest app.manifest -out:app.res
ml64 /c /Fo:code.obj code.asm
midl /out:. iface.idl
bscmake /o:project.bsc input.sbr
```

`-msvc-full` delegates a tool to the installed Microsoft tool and sets
`INCLUDE`/`LIB`/WDK environment values from `msvc-env.txt`:

```bat
toolchain\msvc-compat\cl.exe -msvc-full /nologo /c full.cpp /Fo:full.obj
```

This path uses the real MSVC/WDK/KMDF headers and libraries installed on the
machine; mycl does not redistribute them. Without `-msvc-full`, the bundled
C/C++ subset and WDK shim are used.

`c1.dll`, `c1xx.dll`, `c2.dll`, `mspdb140.dll`, `mspdbcore.dll` and
`mspdbcmf.dll` are mycl compatibility stubs exporting
`mycl_tool_stub_name`/`mycl_tool_stub_version`; they are not Microsoft
components. This is a compatibility surface plus a host-tool bridge, not a
redistribution or reimplementation of Microsoft's proprietary toolchain.

### Local IDE

```bat
tools\start_ide.bat
```

Then open `http://127.0.0.1:8765`. The IDE server is written in C
(`tools/mycl_ide.c`) and serves the website files from `tools/ide_site`
(`index.html`, `style.css`, `app.js`). It provides an editor, a `.exe`/`.sys`
mode selector, Build, Build & Run, and a driver compliance check through
`toolchain/msvc-compat/cl.exe`. It listens only on `127.0.0.1`.

### Desktop IDE (devenv)

```bat
tools\start_devenv.bat
```

`tools/devenv.exe` is a pure Win32/C++ offline desktop IDE with a
Visual Studio-style layout: menu bar, toolbar, Solution Explorer tree,
document tabs, code editor, Output pane, and status bar. It supports:

- Project template wizard: Console Application, Empty Project, WDM Driver,
  KMDF Driver, Windows UI Application, Windows DLL and Static Library
- New Project / New Source / Open / Save / Save As / Close
- `.myclproj` projects with `.exe`, `.sys`, `.win`, `.dll` and `.lib` modes
- Build (F7), Clean, Run (F5), Check Driver
- Windows UI projects build through the installed MSVC/Windows SDK bridge:
  `cl.exe -msvc-full /c` + `rc.exe -msvc-full` + `link.exe -msvc-full
  /SUBSYSTEM:WINDOWS`; Win32 windows launch asynchronously
- Ctrl+N / Ctrl+O / Ctrl+S accelerators
- Syntax-highlighted RichEdit editor for C/C++ keywords, types, comments,
  strings and preprocessor lines
- Code completion: type two identifier characters or press Ctrl+Space for a
  dark popup of keywords, types, document symbols and common APIs; Enter/Tab
  accepts and double-click also inserts
- Auto-close pairs for `(`, `[`, `{`, `"` and `'`; typing an existing closer
  steps over it
- Dark-only theme: owner-drawn menus/buttons/tabs, dark editor, Output pane
  and AI panel
- AI Agent panel with provider selection: GitHub Copilot CLI, OpenAI-compatible
  HTTP API, GLM (Zhipu) and Kimi (Moonshot). Presets set endpoint/model; keys
  are read from the password field or `OPENAI_API_KEY` / `GLM_API_KEY` /
  `ZHIPU_API_KEY` / `MOONSHOT_API_KEY` / `KIMI_API_KEY`.
- AI responses can directly replace the current selection or insert at the
  caret; AI-written ranges are italic with a green background
- Reset button/menu undoes the last AI edit
- AI-assisted completion appears as `AI Complete...` in the gray completion
  popup; Ctrl+Space and normal typing still work
- Git panel and menu: Status, Commit... and Push through `git -C <repo> ...`
- Offline operation through `toolchain/msvc-compat/cl.exe`

This is a lightweight Visual Studio-style shell, not Visual Studio itself.
The project format and editor are mycl-specific.

### Inno Setup installer

An Inno Setup script is provided at `installer/mycl_devenv.iss`. It installs
`devenv.exe`, the toolchain and the four icon files; registers file
associations with `VS1.ico` for the application, `VS2.ico` for source files,
`VS3.ico` for project files and `VS4.ico` for build artifacts; and creates
Start Menu and optional desktop shortcuts with `VS1.ico`.

```bat
ISCC.exe installer\mycl_devenv.iss
```

The script is configuration only; it was not executed as part of this build.

### Release directory

`powershell -ExecutionPolicy Bypass -File tools\build_toolchain.ps1` stages the
runnable distribution under `release\`: `mycl.exe`, `devenv.exe`,
`mycl_ide.exe`, `toolchain\msvc-compat\`, `icons\`, `tools\ide_site\`,
launchers and documentation. Inno Setup reads from `release\` and writes the
generated installer there as well.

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
| C++ feature audit (49 probes) | 49 / 49 |
| Functional regression | 28 / 28 |
| `cl` alias regression | 104 / 104 |
| Concrete project acceptance | 7 / 7 |
| Local IDE build/run API | pass |
| Desktop devenv selftest | pass |
| Desktop IDE highlight/dark/AI/Git checks | pass |
| Desktop IDE code completion | pass |
| Desktop IDE project templates | pass |
| Desktop IDE AI API key/edit/reset/completion | pass |
| Desktop IDE Windows UI build | pass |
| Inno Setup icon/association script | pass |
| Release staging | pass |
| Desktop IDE dark paint fix | pass |
| Desktop IDE VS1 icon and dark chrome | pass |
| Desktop IDE GLM/Kimi providers | pass |
| Desktop IDE AI input fix | pass |
| Desktop IDE AI prompt placeholder | pass |
| Desktop IDE menu sizing fix | pass |
| Self-hosting | pass |
| Local WDK headers | pass |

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
| `tools/build_toolchain.ps1` | Build the MSVC/WDK compatibility tool directory |
| `tools/toolchain_stub.cpp` | Source for mycl DLL compatibility stubs |
| `tools/mycl_ide.c` | C local IDE HTTP server |
| `tools/ide_site/` | IDE website files |
| `tools/start_ide.bat` | Web IDE launcher |
| `tools/devenv.cpp` | Desktop IDE source |
| `tools/start_devenv.bat` | Desktop IDE launcher |
| `installer/mycl_devenv.iss` | Inno Setup installer script |
| `icons/VS1.ico` | Application and shortcut icon |
| `toolchain/msvc-compat/` | Generated tool-name compatibility surface |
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
- **普通结构体使用真实 C ABI**：成员、数组、`sizeof`、初始化以及窄类型读写
  都按真实字节偏移与宽度生成；带方法/继承的 C++ 类型保留 mycl 兼容对象模型。
- **内核安全检查**：编译与链接阶段拒绝用户态 DLL/CRT 导入；`-k` 也会把包含
  用户态导入的 `.sys` 标记为 `NON-COMPLIANT`。
- **MSVC/WDK 工具名兼容层**：`cl.exe`、`link.exe`、`lib.exe`、`dumpbin.exe`
  与 `editbin.exe` 会分发到 mycl；其余指定工具和 PDB DLL 名为明确的兼容桩。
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

对于 `<ntddk.h>`、`<ntifs.h>` 与 `<wdm.h>`，mycl 会先搜索源码同目录，再搜索
`-I` 目录和当前目录；同名本地头文件存在时优先使用。未找到时才使用 mycl 内置
WDK shim，这条路径不需要安装完整 WDK。使用原始 WDK SDK 头文件或 KMDF class
extension 库时仍需要 Windows Kits 10，并通过 `-I`/`INCLUDE` 提供路径。

普通 C 结构体使用真实字节布局：`UNICODE_STRING` 的布局为
`Length@0`、`MaximumLength@2`、`Buffer@8`，`sizeof == 16`。如果驱动导入
`KERNEL32.dll` 或 `msvcrt.dll` 等用户态 DLL，构建会报 `driver safety` 错误，
`-k` 会把该镜像标记为 `NON-COMPLIANT`。

### MSVC/WDK 工具名兼容层

生成工具目录（构建 mycl 时需要一次 MSVC）：

```powershell
powershell -ExecutionPolicy Bypass -File tools\build_toolchain.ps1
```

生成的 `toolchain\msvc-compat` 目录包含指定工具名：

```text
cl.exe link.exe lib.exe dumpbin.exe editbin.exe
rc.exe mt.exe ml.exe ml64.exe midl.exe bscmake.exe
c1.dll c1xx.dll c2.dll mspdb140.dll mspdbcore.dll mspdbcmf.dll
```

已实现工具的使用方式：

```bat
:: 1. 用 cl.exe 编译内核对象
toolchain\msvc-compat\cl.exe /nologo /kernel /c samples\wdm_dbgbprint.c /Fo:wdm.obj

:: 2. 用 link.exe 链接
toolchain\msvc-compat\link.exe /SUBSYSTEM:NATIVE /OUT:wdm.sys wdm.obj

:: 3. 用 dumpbin.exe 检查驱动
toolchain\msvc-compat\dumpbin.exe -k wdm.sys

:: 4. 构建静态库并链接
toolchain\msvc-compat\cl.exe /nologo /c util.c /Fo:util.obj
toolchain\msvc-compat\lib.exe /OUT:util.lib util.obj
toolchain\msvc-compat\link.exe /OUT:app.exe main.obj util.lib
```

`cl.exe` 接受常规 mycl/MSVC 风格参数，并按输入扩展名把 `.rc`、`.asm`、
`.idl`、`.manifest`、`.sbr` 分发给对应工具。`link.exe` 映射 `/OUT:` 与
`/SUBSYSTEM:NATIVE`；其它 Microsoft 专用链接参数会被接受但忽略。`lib.exe`
生成 mycl 静态库，`link.exe` 可以展开并链接其中对象。`dumpbin.exe` 转发到
mycl 的 PE/COFF/PDB/CodeView 检查；`editbin.exe` 把 `/RELEASE` 与
`/CHECKSUM` 映射为 PE 校验和更新。

辅助工具均是 mycl 可用子集：

```bat
rc /Fo:app.res app.rc
mt -manifest app.manifest -out:app.res
ml64 /c /Fo:code.obj code.asm
midl /out:. iface.idl
bscmake /o:project.bsc input.sbr
```

`-msvc-full` 会把工具转发给本机安装的 Microsoft 工具，并从 `msvc-env.txt`
设置 `INCLUDE`/`LIB`/WDK 环境：

```bat
toolchain\msvc-compat\cl.exe -msvc-full /nologo /c full.cpp /Fo:full.obj
```

这条路径使用本机真实 MSVC/WDK/KMDF 头文件与库；mycl 不分发这些私有文件。
不使用 `-msvc-full` 时，走 mycl 内置 C/C++ 子集与 WDK shim。

`c1.dll`、`c1xx.dll`、`c2.dll`、`mspdb140.dll`、`mspdbcore.dll` 和
`mspdbcmf.dll` 是 mycl 兼容桩，只导出 `mycl_tool_stub_name` 与
`mycl_tool_stub_version`，不是 Microsoft 组件。这是一套工具兼容层加主机工具
桥接，不是微软私有工具链的分发或重实现。

### 本地 IDE

```bat
tools\start_ide.bat
```

然后打开 `http://127.0.0.1:8765`。IDE 服务端由 C 编写
（`tools/mycl_ide.c`），网站文件位于 `tools/ide_site`
（`index.html`、`style.css`、`app.js`）。它提供编辑器、`.exe`/`.sys`
模式选择、Build、Build & Run 和驱动合规检查；构建通过
`toolchain/msvc-compat/cl.exe` 完成，服务只监听本机。

### 桌面 IDE（devenv）

```bat
tools\start_devenv.bat
```

`tools/devenv.exe` 是纯 Win32/C++ 的离线桌面 IDE，采用 Visual Studio 风格布局：
菜单栏、工具栏、解决方案资源管理器树、文档标签、代码编辑区、输出窗格和状态栏。
支持：

- 项目模板向导：控制台程序、空项目、WDM 驱动、KMDF 驱动、Windows UI 应用、
  Windows DLL、静态库
- 新建项目 / 新建源文件 / 打开 / 保存 / 另存为 / 关闭
- `.myclproj` 项目，支持 `.exe`、`.sys`、`.win`、`.dll`、`.lib`
- Build（F7）、Clean、Run（F5）、Check Driver
- Ctrl+N / Ctrl+O / Ctrl+S 快捷键
- C/C++ RichEdit 语法高亮：关键字、类型、注释、字符串、预处理行
- 代码补全：输入两个标识符字符或按 Ctrl+Space 弹出深色候选列表，包含关键字、
  类型、当前文档符号和常用 API；Enter/Tab 或双击插入
- 自动补全成对符号：`(`、`[`、`{`、`"`、`'`；输入已有闭合符号时直接跳过
- 全深色主题：自绘菜单/按钮/标签页，以及深色编辑区、输出窗格和 AI 面板
- AI Agent 面板：可选择 GitHub Copilot CLI、OpenAI 兼容 HTTP API、GLM（智谱）
  或 Kimi（Moonshot）；预设自动填写 Endpoint/Model，API Key 取自输入框或
  `OPENAI_API_KEY` / `GLM_API_KEY` / `ZHIPU_API_KEY` / `MOONSHOT_API_KEY` /
  `KIMI_API_KEY` 环境变量
- AI 响应可直接替换选中代码或在光标处插入；AI 修改显示为斜体绿底
- Reset 按钮/菜单撤销最近一次 AI 修改
- 补全候选中的 `AI Complete...` 调用 AI 介入补全，候选列表为灰色
- Git 菜单：Status、Commit...、Push，通过 `git -C <repo> ...` 执行
- Windows UI 项目通过本机 MSVC/Windows SDK 桥接构建：
  `cl.exe -msvc-full /c` + `rc.exe -msvc-full` + `link.exe -msvc-full
  /SUBSYSTEM:WINDOWS`；GUI 程序异步启动，不阻塞 IDE
- 通过 `toolchain/msvc-compat/cl.exe` 离线工作

这是轻量级 Visual Studio 风格外壳，不是 Visual Studio 本身；项目格式和编辑器
都是 mycl 自有实现。

### Inno Setup 安装包

安装脚本位于 `installer/mycl_devenv.iss`。它安装 `devenv.exe`、工具链和四个
图标文件；使用 `VS1.ico` 作为程序与快捷方式图标，`VS2.ico` 关联源码，
`VS3.ico` 关联项目/方案，`VS4.ico` 关联构建产物；并在开始菜单和桌面
（可选）创建快捷方式。

```bat
ISCC.exe installer\mycl_devenv.iss
```

该脚本仅为配置，本次构建未执行安装器。

### 发布目录

执行 `powershell -ExecutionPolicy Bypass -File tools\build_toolchain.ps1` 后，
可运行发布产物会统一放在 `release\`：`mycl.exe`、`devenv.exe`、
`mycl_ide.exe`、`toolchain\msvc-compat\`、`icons\`、`tools\ide_site\`、
启动脚本和文档。Inno Setup 也从 `release\` 读取文件，并将安装包输出到该目录。

### 自举

```bat
mycl.exe -make -f Makefile.self self
```

编译器可以编译自身一次（第 1 代）。多代自举与 generation-2 固定点检测不随
本版本发布。

### 验证

| 测试集 | 结果 |
|--------|------|
| C++ 特性审计（49 个探针）| 49 / 49 |
| 功能回归 | 28 / 28 |
| `cl` 参数回归 | 104 / 104 |
| 具体工程验收 | 7 / 7 |
| 本地 IDE 构建/运行 API | 通过 |
| 桌面 devenv 自检 | 通过 |
| 桌面 IDE 高亮/深色/AI/Git 检查 | 通过 |
| 桌面 IDE 代码补全 | 通过 |
| 桌面 IDE 项目模板 | 通过 |
| 桌面 IDE AI Key/改码/Reset/补全 | 通过 |
| 桌面 IDE Windows UI 构建 | 通过 |
| Inno Setup 图标/关联脚本 | 通过 |
| Release 产物目录 | 通过 |
| 桌面 IDE 深色绘制修复 | 通过 |
| 桌面 IDE VS1 图标与深色外框 | 通过 |
| 桌面 IDE GLM/Kimi Provider | 通过 |
| 桌面 IDE AI 输入修复 | 通过 |
| 桌面 IDE Prompt 占位符 | 通过 |
| 桌面 IDE 菜单显示修复 | 通过 |
| 自举 | 通过 |
| 本地 WDK 头文件 | 通过 |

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
| `tools/build_toolchain.ps1` | 构建 MSVC/WDK 工具名兼容层 |
| `tools/toolchain_stub.cpp` | mycl DLL 兼容桩源码 |
| `tools/mycl_ide.c` | C 本地 IDE HTTP 服务 |
| `tools/ide_site/` | IDE 网站文件 |
| `tools/start_ide.bat` | Web IDE 启动脚本 |
| `tools/devenv.cpp` | 桌面 IDE 源码 |
| `tools/start_devenv.bat` | 桌面 IDE 启动脚本 |
| `installer/mycl_devenv.iss` | Inno Setup 安装包脚本 |
| `icons/VS1.ico` | 程序与快捷方式图标 |
| `toolchain/msvc-compat/` | 生成的工具名兼容目录 |
| `AUDIT_GAPS.md` | 能力审计与已知限制 |

本仓库不附带 Microsoft SDK/WDK 头文件；请安装 Windows Kits 10 或自行提供
头文件搜索路径。

### 许可证

MIT — 见 [LICENSE](LICENSE)。
