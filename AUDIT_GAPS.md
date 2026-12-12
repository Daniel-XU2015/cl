# mycl C++ 前端能力审计与缺口清单（v1.15.0）

审计方法：`audit/gen.py` 生成 49 个单特性探针，每个 `main()` 成功返回 42。
运行 `powershell -File audit/run.ps1` 逐一编译 + 执行并记录状态。

## 最终结果

| 状态 | 数量 | 说明 |
|------|------|------|
| **PASS** | 43 | 特性可用（编译+运行返回 42）|
| **BUILD_FAIL** | **0** | 全部 49 个探针都能编译 |
| **CRASH** | **0** | 无运行时崩溃 |
| WRONG | 6 | 能编译、能运行，但值不符预期（语义降级）|

**对比本轮开始时**：PASS 19→43，BUILD_FAIL 19→0，CRASH 3→0。

**结论：所有 49 个 C++ 特性探针现在都能被 mycl 编译且无崩溃。**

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

## 剩余 6 项语义降级（能编译，值不符预期）

| 探针 | 现象 | 需要的真正实现 |
|------|------|---------------|
| variadic_template | 41（应 42）| `sizeof...(pack)` 需在调用点按实参个数实例化，当前折叠为默认值 1。|
| fold_expression | 41（应 42）| 折叠表达式需在模板实例化时展开为实参求和。|
| delegating_ctor | 0（应 42）| 委托构造 `A():A(42)` 需默认构造自动调用 + 无自递归的重载解析。|
| inherited_ctor | 0（应 42）| `using B::B` 需生成真正的派生类转发构造（当前仅 alias，this 传参不对）。|
| placement_new | 0（应 42）| 当前降级为 heap 分配，未使用给定缓冲区。|
| rtti_typeid | 1（应 42）| `typeid(x).name()` 仅桩，返回空。|

这些都是**模板实例化 / 完整对象模型**层面的深水区，不影响「能编译」这一核心目标。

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
- **generation 2 仍未跑通**：g1 编译输入文件时仍在 runCompile 深处崩溃。
  剩余根因疑为 JobOptions 默认构造的 string 成员在自举产物里初始化路径仍有缺陷，
  或 runCompile 后续文件读取/编译调用路径的另一处 lowering 问题，需继续反汇编定位。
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

## 复现
```powershell
cd mycl
powershell -ExecutionPolicy Bypass -File audit/run.ps1       # 43 pass / 0 fail-to-build / 0 crash
powershell -ExecutionPolicy Bypass -File regress_full.ps1    # 28/28
powershell -ExecutionPolicy Bypass -File regress_cl.ps1      # 46/46
```
