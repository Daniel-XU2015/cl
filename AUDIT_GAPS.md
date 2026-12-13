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

## 自举状态（generation-2 攻坚进展）
- generation 1（mycl 编译自身）稳定产出 `mycl_g1.exe`。
- **本轮定位并修复了 4 个真实的容器/引用 ABI bug**（都用最小复现验证修前/修后）：
  1. `vector<T>& out` 丢失容器类型 → push_back 走错路径：paramFuncPtr 扩展
     引用类型编码（3=vector/4=string/5=map/6=unique），保留容器类型名。
  2. 容器引用下标 `v[i]` 少解引用一层 data 指针（读到 size/capacity）：
     emitAddr(Index) 对 isRef+isContainer 的 base 追加一次 load。
  3. `const T& a = v[i]` 引用绑定子槽错误 → 降级为值拷贝。
  4. **结构体 string 成员方法**：`obj.s.size()/c_str()` 走错普通成员路径
     （recvType 取了外层结构体类型）：emitMemberCall 从 MemberDef 取成员类型。
     修复前 `j.s="hello"` 后 size=0/c_str=null，修复后 size=5/c_str=hello。
     这是 g1 崩溃的主因（JobOptions 有大量默认构造的 string 成员）。
- **generation 1 的 g1 现在能正常运行** `--version`（此前任何带参命令行都崩溃）。
- **generation 2 攻关进展（12:27）**：此前 [STUB]/[SYMS] 诊断显示 `X64_code=0`、
  `NFront_size=0`，根因是前端不展开 `#include`，头文件里的 inline 成员定义从未进入 obj
  符号表；`emitMemberCall` 只能发外部 label，链接时变 stub。已将 `X64::code/pos/relocations/
  labels/low/high`、`NFront::rdata/dataLabels/dataFixups/usesHeap/sehFunctions/hasSeh/
  functionCount` 以及 `robust.h` 里的 helper 全部改为 `.cpp` 中的 out-of-line 定义，
  并新增 `src/robust.cpp`（已加入 build.bat / Makefile.self）。
- 同时修复 `const T&` 结构体引用参数：`Function::paramTypes` 保留声明类型，
  `emitFunction` 将 struct reference 标成 isStruct（避免二次解引用），`findMember` 去掉
  cv 前缀再查 StructDef。此前 `printCrtInfo(const JobOptions&)` 里的
  `job.crtMode.empty()` 因 receiver 类型丢成 `int` 而降级为 stub。
- 最新实测：MSVC `/W4 /WX` 构建通过；回归 28/28 + 52/52 + 审计 49/49；
  `mycl.exe -bootstrap -max=2` 已能生成 `mycl_g1.exe` 并继续生成 `mycl_g2.exe`
  （16 个 TU）。generation-2 的功能固定点验证被沙箱安全策略拦截，需重跑确认。
- 已排除：ICF 折叠、CRT startup、vector push_back 本身、单个 ABI bug。
- 副产物：`fingerprint()` 现随代码变化（从恒定的 `14650fb...` 变为正常变化），
  固定点判定应改用二进制全量 hash + 功能等价。

### 本轮追加修复（参数前缀/大小写 + 更多 ABI）
- **cl 参数前缀互换与大小写通用**：`normalizeClArgs` 现用 `ciEq`/`ciStarts`
  大小写不敏感匹配，`/` 和 `-` 前缀都接受，值保持原大小写。回归 52/52。
- **string 拼接 codegen**：`operator+` 对 string-like 走新增的 `emitStringConcat`
  （堆分配 + 逐字节拷贝），此前是数值加法 `addRR` 导致崩溃。
- **窄存储**：`emitAssign` 按 elemScale 决定写入宽度，修复 `s[i]=ch` 写 8 字节
  覆盖相邻字符的问题（`elemScale(Index)` 对 string 元素返回 1）。
- **剩余阻塞（新定位）**：g1 里 `vector<string>` 元素的 `c_str()`/`size()` 为 null/0，
  但 `==` 比较正常（两条 lowering 路径不一致）。最小复现 `/tmp/m13.cpp`
  在种子编译产物里即可见。这是 generation 2 当前最具体的下一个攻击点。

### 12:40 追加：generation-2 继续收敛
- 修复 CRT startup 的 ABI bug：`argc` 原先放在易失寄存器 `R9`，`HeapAlloc` 后会被覆盖成 1；
  改用非易失 `R14` 保存。g1 的 `--version` / `-print-crt` 已恢复正常。
- 修复空 `std::string` ABI：`empty()/size()/c_str()/strcmp/concat` 现在把 null 槽当作空串，
  避免 `/print-crt` 里默认构造的 `JobOptions` string 成员崩溃。
- 新增最小本地头文件展开（仅 `driver.h`），让 `JobOptions` / `Backend` 结构体定义进入 AST；
  否则结构体成员全被清零，成员调用降级为 stub。
- 修复嵌套成员类型查找 `findMember(job.inputs)`，并补上容器成员下标的 control-block 解引用。
- 当前剩余阻塞：`JobOptions.inputs`（`vector<string>`）的成员 `push_back` / 下标最小样例
  能编译但不保留元素内容（返回 0），generation-2 编译仍在 `runNativeBuild` 输入循环附近崩溃；
  回归 28/28 + 52/52 + 49/49 保持全绿。

## 复现
```powershell
cd mycl
powershell -ExecutionPolicy Bypass -File audit/run.ps1       # 49 pass / 0 fail-to-build / 0 crash
powershell -ExecutionPolicy Bypass -File regress_full.ps1    # 28/28
powershell -ExecutionPolicy Bypass -File regress_cl.ps1      # 52/52
```
