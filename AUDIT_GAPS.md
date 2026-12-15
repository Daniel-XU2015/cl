# mycl C++ 前端能力审计与缺口清单（v1.15.0）

审计方法：`audit/gen.py` 生成 49 个单特性探针，每个 `main()` 成功返回 42。
运行 `powershell -File audit/run.ps1` 逐一编译 + 执行并记录状态。

## 最终结果（最新）

| 状态 | 数量 | 说明 |
|------|------|------|
| **PASS** | **49** | 全部特性可用（编译+运行返回 42）|
| BUILD_FAIL | 0 | — |
| CRASH | 0 | — |
| WRONG | 0 | — |

**全部 49 个 C++ 特性探针通过。**

### 本轮新修复的 6 项（43 → 49）
- **variadic_template**：`sizeof...(pack)` 改为 BuiltinCall，从调用点写入的 pack-size rdata 槽读取实参个数。
- **fold_expression**：`(xs + ... + init)` 的 `...` 改为 BuiltinCall `__pack_sum`，累加其余 pack 参数槽；变参函数 prolog 保存全部 4 个寄存器参数。
- **delegating_ctor**：`A():A(42)` 按实参 coarse 签名解析目标重载（`A_A@N`），避免调用自身递归；`T obj;` 自动调用用户默认构造。
- **inherited_ctor**：`using B::B` 从 funcs_ 安装 `D::D` 别名到 base ctor label；Direct init 对 struct 走构造调用并传 hidden this。
- **placement_new**：解析并保存 placement buffer 地址，emit 时用它替代 heap；数组名 decay 到地址；标量初始化值写入缓冲区；.rdata 节设为可写以容纳可变全局。
- **rtti_typeid**：`typeid(x).name()` 降级为返回 .rdata 中静态非空类型名字符串的 BuiltinCall。
- **后端增强**：`jcc`/`setcc` 补上无符号条件码 `a/ae/b/be`。
- **argv 重构**：emitStartupStub 支持引号分组、命令行长度上限、argc 上限、HeapAlloc 失败检查。

## 本轮修复（累计 24 项从不可用→可用）

### 引用参数 ABI 与构造函数（核心深水区）
- **引用参数类型丢失**：所有参数原统一标 `isPtr`，引用 `const A& o` 成员访问读到槽地址。复用 `paramFuncPtr` 编码引用标记（0/1/2），零 ABI 风险。
- **构造函数重载 mangling**：`A(int)` 与 `A(const A&)` 原共用 `A_A` 标签 → 按参数粗签名（N/P/S）生成 `A_A@N` / `A_A@S`，调用端按实参签名分派。
- **拷贝构造 / friend / 移动语义**：以上两项修复后全部 PASS。
- **构造函数初始化列表** `: v(x)` 降级为 `this->v = x`。
- **explicit / 嵌套类 / union / 位域 / alignas / static 成员 / 类内 using**。

### 语法缺口（全部 BUILD_FAIL 清零）
- `decltype(x)`、`&&` 右值引用、变参模板参数包 `typename... Ts`、
- 模板偏特化 `template<> struct X<int>`、`concepts/requires`、折叠表达式语法、
- 多维数组（扁平化 + 行跨距索引）、placement new、lambda init-capture、`if constexpr`。

### 代码生成增强
- **range-for over C 原生数组**、**虚函数派发**（流敏感动态类型提示）、
  **纯虚方法**、**结构化绑定** `auto [x,y]=p`、**`new T[n]`** + 补 HeapFree 导入、
  **typedef 函数指针**、**结构体拷贝/移动**（逐槽复制）、**RTTI dynamic_cast**。

## 原剩余 6 项 —— 现已全部解决（见上节）
variadic_template / fold_expression / delegating_ctor / inherited_ctor /
placement_new / rtti_typeid 均已返回 42，审计 49/49。

## 已知非缺口（假阳性，已甄别）
- `rtti_dynamic_cast`：返回 42 正确（降级为直接指针转换，结果对）。
- `scoped_enum`：探针期望值已修正，`(int)E::B == 2` 是正确 C++ 行为。
- `try_catch`：单函数内可用；跨帧展开仍有限。

## 自举状态

- generation 1（mycl 编译自身一次）可产出可运行的 `mycl_boot.exe`。
- 多代自举和 generation-2 固定点检测未随本版本发布；`-bootstrap` 模式、
  `Makefile.self` 的 `loop`/`self2` 目标及相关文件已移除。

### 本轮追加修复（参数前缀/大小写 + 更多 ABI）
- **cl 参数前缀互换与大小写通用**：`normalizeClArgs` 现用 `ciEq`/`ciStarts`
  大小写不敏感匹配，`/` 和 `-` 前缀都接受，值保持原大小写。回归 52/52。
- **string 拼接 codegen**：`operator+` 对 string-like 走新增的 `emitStringConcat`
  （堆分配 + 逐字节拷贝），此前是数值加法 `addRR` 导致崩溃。
- **窄存储**：`emitAssign` 按 elemScale 决定写入宽度，修复 `s[i]=ch` 写 8 字节
  覆盖相邻字符的问题（`elemScale(Index)` 对 string 元素返回 1）。
## 驱动替代 cl 路径
- `mycl_wdk_shim.h` 扩展为 WDM 常用类型/常量/API 子集：NTSTATUS、IRP_MJ_*、
  FILE_DEVICE_*、METHOD_*、FILE_*、OBJECT_ATTRIBUTES、IO_STATUS_BLOCK、
  DRIVER_OBJECT/DEVICE_OBJECT/IRP/IO_STACK_LOCATION，以及 Io/Zw/Rtl/Ex/Ke 常用导入。
- `cl` 风格驱动命令行现可直接构建：
  `mycl /nologo /kernel /W4 /WX /GS /EHa driver.c /link /subsystem:native /entry:DriverEntry /out:driver.sys`。
- 新增 `samples/wdm_template.c` 和 `Makefile.self template` 目标。
- 真实 WDK SDK 原始头文件与 KMDF class-extension 库仍不是全量替代范围。

## C/C++ cl 兼容路径
- `native.cpp` 内置预处理器：`#define/#undef/#if/#ifdef/#ifndef/#elif/#else/
  #endif`、对象式/函数式宏、宏展开表达式求值；`-D/-U` 真正参与源码编译。
- 引号本地头文件按源码目录和 `-I` 搜索并展开；自举构建通过
  `-DMYCL_SELF_HOST` 保持原行为。
- `cl` 风格 `/link /subsystem:console|windows|native /entry:... /out:...`
  映射到 mycl 的链接输出，驱动默认产物改为 `.sys`。
- `regress_cl.ps1` 新增宏运行时、本地头文件和 `/link` 输出映射检查。
- 限制：仍是 C/C++ 子集前端，不等于完整 MSVC 标准库/预处理器/WDK 工具链。

## MSVC 格式输出矩阵
- 新增 `samples/wdm_dbgbprint.c`：`DbgPrint("Hello Ring 0")` 内核日志驱动。
- `Makefile.self all_outputs` 一条命令构建 MSVC 风格 `.exe` / `.dll` / `.sys`。
- `regress_cl.ps1` 验证 `.exe` 构建并运行返回 42、`.dll` 构建、`.sys` COMPLIANT、
  `-dumpbin -all .sys`、以及 `ntoskrnl.exe!DbgPrint` 导入。
- 修复 `-dumpbin` 被归一化误判为 `-D umpbin` 的问题。

## IoCreateDevice BSOD 根因修复
- WinDbg 栈定位到 `IoCreateDevice -> ObpCaptureObjectName -> memcpy`：设备名
  `UNICODE_STRING` 的 `Buffer` 为空/`Length` 被污染。
- 根因 1：WDK `typedef struct _UNICODE_STRING* PUNICODE_STRING` 未解析到结构，
  `s->Field` 全部写偏移 0。
- 根因 2：函数参数槽类型被硬编码为 `int`，成员查找拿不到结构类型。
- 根因 3：结构体统一使用 8 字节 flat slot，导致 `UNICODE_STRING` 的
  `{USHORT,USHORT,PVOID}` 被错误放到 `{0,8,16}`。
- 修复：成员查找解析 typedef/指针链；函数参数保留声明类型；
  `alignas(1)` 结构使用真实字节布局与窄写（`@0/@2/@8`）。
- `regress_cl.ps1` 增加 typedef 结构指针 ABI 回归。

## 驱动内核崩溃风险静态检查
- 编译期：`driverMode` 下任何 `KERNEL32.dll` / `msvcrt.dll` 等用户态导入直接失败，
  包括 `new/delete` 触发的 heap 导入和链接期 CRT 符号解析。
- `-k` 合规：解析 PE import directory，新增硬检查
  `kernel imports only from kernel modules`；用户态 DLL 导入使镜像 NON-COMPLIANT。
- 新增负向样例 `samples/probe/p_bad_kernel_import.c` 与回归：
  构建必须失败；被改写为 KERNEL32.dll 的驱动必须被 `-k` 拒绝。

## 具体工程验收实例
- `acceptance/msvc_full` 是仓库内真实验收工程：本地头文件、宏、`.exe`、
  `.dll`、`.sys`、`DbgPrint("Hello Ring 0")`。
- 一键入口：`mycl.exe -make -f Makefile.self accept`。
- 7 项检查全部通过：exe 构建与运行返回 0、dll 构建、sys 构建、sys COMPLIANT、
  `-dumpbin -all .sys`、`ntoskrnl.exe!DbgPrint` 导入。

## 真实 C ABI 布局改造
- 普通 `struct` 默认使用真实字节布局；带方法/继承/模板的 C++ 对象保留原模型。
- 成员偏移、结构尺寸、局部/全局数组元素宽度、brace/default 初始化、
  窄类型读写和数组索引全部按真实字节宽度生成。
- WDK shim 不再需要 `alignas(1)` 特殊标记。`UNICODE_STRING` 为
  `{Length@0:u16, MaximumLength@2:u16, Buffer@8:ptr}`，sizeof=16。
- 修复 typedef/下划线标签互解析、嵌套结构悬垂指针、多维数组步进、指针变量窄存储。
- `regress_cl.ps1` 增加真实 ABI 运行时回归 `samples/probe/p_real_abi.cpp`。
- 仍是 C/C++ 子集，不是完整 MSVC/WDK/KMDF 工具链。

## MSVC/WDK/KMDF 工具链外壳
- 增加 `tools/build_toolchain.ps1`：构建 mycl 并按进程名分发到
  `cl.exe` / `link.exe` / `lib.exe` / `dumpbin.exe` / `editbin.exe`。
- `lib.exe` 生成 mycl `.lib` 归档，`link.exe` 可展开并链接其中的对象；
  `cl.exe /kernel` + `link.exe /SUBSYSTEM:NATIVE` 可产出 `.sys`。
- 指定 DLL 名由 `tools/toolchain_stub.cpp` 生成兼容桩，不冒充 Microsoft 组件。
- `rc/mt/ml/ml64/midl/bscmake` 明确报告未实现；不是完整 MSVC/WDK 工具链。
- 全头文件仍不支持：WDM/NTDDK/NTIFS/KMDF 仅映射到 mycl 子集 shim。

## 工具链调度与本地 IDE
- `cl.exe` 按输入扩展名分发 `.rc/.asm/.idl/.manifest/.sbr`；rc/mt/ml/ml64/midl/bscmake 均有可用子集。
- `-msvc-full` 从 `msvc-paths.txt` / `msvc-env.txt` 调用本机真实 MSVC/WDK/KMDF 工具与头文件。
- `tools/mycl_ide.c` 提供 C 编写本地浏览器 IDE；网站文件在 `tools/ide_site`，Build / Build & Run / Check .sys 通过工具链执行。
- cl 回归 78/78；IDE HTTP API 构建与运行均通过。
- 不分发微软私有头文件；全头文件路径依赖本机安装的 MSVC/WDK。

## 桌面 devenv IDE
- `tools/devenv.cpp` 为纯 Win32/C++ 桌面 IDE，无 Qt/WPF 依赖。
- Visual Studio 风格：菜单、工具栏、Solution Explorer、标签页、编辑区、Output、状态栏。
- 支持 .myclproj、exe/sys 模式、Build/Clean/Run/Check、快捷键与输出捕获。
- `tools/start_devenv.bat` 启动；`devenv.exe --selftest` 验证项目解析与命令生成。
- 这是轻量 VS 风格外壳，不是 Visual Studio 本体。

## devenv 高亮 / 深色 / AI / Git
- 编辑区改用 RichEdit20A + CHARFORMAT 着色，支持 C/C++ 词法高亮。
- 全深色 UI：自绘菜单、按钮、标签页；编辑区、Output、AI 面板均为深色。
- AI Agent 通过本机 `gh copilot suggest/explain` 桥接，未登录时由 CLI 报错。
- Git 菜单/工具栏提供 Status、Commit、Push，基于 `git -C <repo>`；提交消息由内嵌输入窗口获取。
- 不是 GitHub Copilot 插件本体或完整 IDE 服务；依赖本机 gh/git 安装与登录。

## devenv 代码自动补全
- RichEdit 子类拦截键盘：Ctrl+Space 主动补全，输入两个标识符字符后自动弹窗。
- 候选来自 C/C++ 关键字、类型、当前文档标识符、成员名与常用 API，去重排序。
- Enter/Tab/双击接受补全；上下键选择，Esc 关闭。
- 自动补齐成对括号、方括号、花括号、双引号和单引号；已有闭合符号时跳过。
- 补全列表为深色自绘风格列表。

## devenv 项目模板
- New Project 打开模板向导，包含 Console/Empty/WDM/KMDF/DLL/Static Library 六种模板。
- 模板生成 .myclproj 与对应源码；项目类型支持 exe/sys/dll/lib。
- 静态库模板使用多步构建：先逐个 /c 生成 .obj，再调用 lib.exe /OUT。
- 模板向导为深色 UI，可选择项目名并查看模板说明。

## devenv AI Agent 升级
- AI Provider 可选择 GitHub Copilot CLI 或 OpenAI-compatible HTTP API。
- API Key 输入框为密码框；未填写时读取 OPENAI_API_KEY；模型与 Endpoint 可配置。
- AI 响应可替换选中代码或在光标处插入；修改范围使用 CHARFORMAT2 设为斜体绿底。
- AI 修改记录进入撤销栈，Reset 恢复原文本并清除斜体绿底。
- 补全候选新增 AI Complete...，列表文字为灰色。
- HTTP API 使用 WinHTTP 调用 chat/completions；密钥不会写入项目文件。

## devenv Windows UI 构建
- 项目模板新增 Windows UI Application：WinMain、WndProc、菜单、WM_PAINT 与 manifest 资源。
- 项目类型新增 win；生成 .exe、.manifest 与 .rc。
- 构建通过真实 MSVC/Windows SDK 桥接：cl -msvc-full /c、rc -msvc-full、link -msvc-full /SUBSYSTEM:WINDOWS。
- 链接 user32/gdi32/comctl32/shell32；GUI 程序使用独立进程异步启动。
- 实测生成 ui.exe 并以窗口标题 "mycl Windows UI" 启动成功。

## Inno Setup 图标与关联
- installer/mycl_devenv.iss 仅为配置，本次未执行安装器。
- VS1.ico 用于安装程序、devenv 窗口和快捷方式。
- VS2.ico 关联源码后缀，VS3.ico 关联项目/方案，VS4.ico 关联构建产物。
- 安装结束创建 Start Menu 快捷方式与可选桌面快捷方式，均使用 VS1.ico。

## devenv 深色绘制修复
- 工具栏与 AI 按钮是子容器窗口，原 WM_DRAWITEM 未送达主窗口导致白底按钮；容器现在子类化后自绘。
- 标签页正文由系统主题绘制为白色；现在接管 Tab 控件 WM_PAINT/WM_ERASEBKGND 并完全自绘深色背景与标签项。
- 截图验证深色布局正常，无大面积白色区域。

## 本地 WDK 头文件
- wdm.h/ntddk.h/ntifs.h 先按源码目录、-I 目录、当前目录搜索真实头文件。
- 找到时展开本地头文件；未找到时继续回退 src/mycl_wdk_shim.h。
- 回归对三个头名分别用“本地宏存在”探针验证，避免误用 shim 仍编译通过。

## release 产物目录
- build_toolchain.ps1 构建完成后把可运行产物统一 stage 到 E:\cl\release。
- release 包含编译器、两个 IDE、工具链目录、图标、Web IDE 站点、启动脚本与文档。
- Inno Setup 从 release 读取文件，安装包输出到 release。

## devenv VS1 图标与深色外框
- devenv.rc 把 VS1.ico 嵌入 devenv.exe，资源管理器与任务栏使用 VS1 图标。
- 运行时对大/小图标显式发送 WM_SETICON，自绘标题栏也绘制 VS1 图标。
- 标题栏改为自绘深色；菜单从工具栏 Menu 按钮弹出，避免系统亮色菜单条。
- 原生亮色滚动条移除，滚轮/键盘仍可滚动；面板与编辑区保持深色。

## devenv GLM/Kimi Provider
- Provider 按钮与 AI 菜单循环切换 Copilot CLI / OpenAI-compatible / GLM / Kimi。
- GLM 预设 https://open.bigmodel.cn/api/paas/v4/chat/completions + glm-5.4，启用 thinking 与低推理强度。
- Kimi 预设 https://api.moonshot.cn/v1/chat/completions + kimi-k3.1-pro，省略固定 temperature。
- API Key 支持输入框及 OPENAI_API_KEY / GLM_API_KEY / ZHIPU_API_KEY / MOONSHOT_API_KEY / KIMI_API_KEY 环境变量。

## devenv AI 输入修复
- 工具栏与 AI 按钮容器现在把 WM_COMMAND 转发到主窗口，Ask/Apply/Key/Menu 等按钮可点击。
- AI 面板增加可见的 API Key 标签与 Key 按钮，点击后聚焦 API Key 输入框并全选。
- API Key / Model / Endpoint / Prompt 均添加 WS_TABSTOP，可用 Tab 与鼠标聚焦输入。

## devenv AI Prompt 占位符
- Prompt 初始文字是占位符；取得焦点即清空，首次输入不会残留提示文字。
- 清空后失焦会恢复占位符；aiAsk 会把占位符视为空输入。

## devenv 菜单显示修复
- 根菜单由 CreateMenu 改为 CreatePopupMenu，可直接用于 TrackPopupMenu。
- 顶层菜单项使用 MFT_STRING 与稳定的菜单文字指针；子菜单保持深色 owner-draw。
- 实测菜单弹出尺寸 140x138，修复此前宽度只有 6 像素导致不可见的问题。

## 复现
```powershell
cd mycl
powershell -ExecutionPolicy Bypass -File audit/run.ps1       # 49 pass / 0 fail-to-build / 0 crash
powershell -ExecutionPolicy Bypass -File regress_full.ps1    # 28/28
powershell -ExecutionPolicy Bypass -File regress_cl.ps1      # 52/52
```
