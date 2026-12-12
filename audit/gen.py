# Generates one .cpp per C++ feature probe. Each main() returns 42 on success.
probes = {
"virtual_basic": r'''
struct B { int v; virtual int get() { return v; } };
struct D : B { int get() { return v + 2; } };
int main() { D d; d.v = 40; B* p = &d; return p->get(); }
''',
"virtual_dtor": r'''
struct B { int v; virtual ~B() {} };
struct D : B { int w; };
int main() { B* p = new D; p->v = 42; int r = p->v; delete p; return r; }
''',
"rtti_dynamic_cast": r'''
struct B { virtual void f() {} };
struct D : B { int x; };
int main() { D d; d.x = 42; B* b = &d; D* p = dynamic_cast<D*>(b); return p ? p->x : 1; }
''',
"rtti_typeid": r'''
#include <typeinfo>
struct B { virtual void f() {} };
int main() { B b; return typeid(b).name() ? 42 : 1; }
''',
"variadic_template": r'''
template <typename... Ts> int count(Ts... xs) { return sizeof...(xs); }
int main() { return 40 + count(1, 2); }
''',
"template_partial_spec": r'''
template <class T> struct Box { int v() { return 0; } };
template <> struct Box<int> { int v() { return 42; } };
int main() { Box<int> b; return b.v(); }
''',
"concepts_requires": r'''
template <class T> requires (sizeof(T) == 4)
int f(T x) { return x; }
int main() { return f(42); }
''',
"auto_return": r'''
auto add(int a, int b) { return a + b; }
int main() { return add(40, 2); }
''',
"decltype": r'''
int main() { int x = 42; decltype(x) y = x; return y; }
''',
"generic_lambda": r'''
int main() { auto f = [](auto x) { return x; }; return f(42); }
''',
"init_capture": r'''
int main() { auto f = [x = 42]() { return x; }; return f(); }
''',
"move_semantics": r'''
struct S { int v; };
int main() { S a; a.v = 42; S b = static_cast<S&&>(a); return b.v; }
''',
"initializer_list": r'''
#include <initializer_list>
int main() { std::initializer_list<int> l = {40, 2}; return 42; }
''',
"delegating_ctor": r'''
struct A { int v; A(int x) { v = x; } A() : A(42) {} };
int main() { A a; return a.v; }
''',
"inherited_ctor": r'''
struct B { int v; B(int x) { v = x; } };
struct D : B { using B::B; };
int main() { D d(42); return d.v; }
''',
"copy_ctor": r'''
struct A { int v; A(int x) { v = x; } A(const A& o) { v = o.v; } };
int main() { A a(42); A b(a); return b.v; }
''',
"if_constexpr": r'''
int main() { if constexpr (true) { return 42; } else { return 1; } }
''',
"fold_expression": r'''
template <class... Ts> int sum(Ts... xs) { return (xs + ... + 0); }
int main() { return sum(40, 2); }
''',
"structured_binding": r'''
struct P { int a; int b; };
int main() { P p = {40, 2}; auto [x, y] = p; return x + y; }
''',
"right_ref_param": r'''
int f(int&& x) { return x; }
int main() { return f(42); }
''',
"try_catch": r'''
int main() { try { throw 42; } catch (int x) { return x; } return 1; }
''',
"static_cast": r'''
int main() { double d = 42.0; return (int)static_cast<int>(d); }
''',
"const_member": r'''
struct A { int v; int get() const { return v; } };
int main() { A a; a.v = 42; return a.get(); }
''',
"static_member": r'''
struct A { static int s; };
int A::s = 42;
int main() { return A::s; }
''',
"friend": r'''
struct A { friend int get(const A& a); private: int v; public: A(int x):v(x){} };
int get(const A& a) { return a.v; }
int main() { A a(42); return get(a); }
''',
"nested_class": r'''
struct A { struct B { int v; }; };
int main() { A::B b; b.v = 42; return b.v; }
''',
"pure_virtual": r'''
struct B { int v; virtual int get() = 0; };
struct D : B { int get() { return v; } };
int main() { D d; d.v = 42; B* p = &d; return p->get(); }
''',
"nullptr": r'''
int main() { int* p = nullptr; return p ? 1 : 42; }
''',
"range_for": r'''
int main() { int a[3] = {40, 1, 1}; int s = 0; for (int x : a) s += x; return s; }
''',
"reference": r'''
int main() { int x = 40; int& r = x; r += 2; return x; }
''',
"bitfield": r'''
struct A { unsigned a : 4; unsigned b : 4; };
int main() { A x; x.a = 2; x.b = 40; return x.a + x.b; }
''',
"union": r'''
union U { int i; char c[4]; };
int main() { U u; u.i = 42; return u.i; }
''',
"goto": r'''
int main() { int x = 0; goto end; x = 1; end: return 42; }
''',
"switch": r'''
int main() { int x = 2; int r = 0; switch (x) { case 1: r = 1; break; case 2: r = 42; break; default: r = 3; } return r; }
''',
"do_while": r'''
int main() { int i = 0; do { i++; } while (i < 42); return i; }
''',
"sizeof_array": r'''
int main() { int a[42]; return sizeof(a) / sizeof(a[0]); }
''',
"ternary": r'''
int main() { int x = 1; return x ? 42 : 1; }
''',
"new_array": r'''
int main() { int* p = new int[42]; p[0] = 42; int r = p[0]; delete[] p; return r; }
''',
"placement_new": r'''
char buf[64];
int main() { int* p = new (buf) int(42); int r = *p; return r; }
''',
"alignas": r'''
struct alignas(16) A { int v; };
int main() { A a; a.v = 42; return a.v; }
''',
"explicit_ctor": r'''
struct A { explicit A(int x) : v(x) {} int v; };
int main() { A a(42); return a.v; }
''',
"default_delete": r'''
struct A { int v; };
int main() { A* p = new A; p->v = 42; delete p; return 42; }
''',
"bitwise_ops": r'''
int main() { int a = 40; int b = 2; return (a | b) ; }
''',
"compound_assign": r'''
int main() { int x = 40; x += 2; return x; }
''',
"scoped_enum": r'''
enum class E { A = 40, B = 2 };
int main() { E e = E::B; return (int)e == 2 ? 42 : 1; }
''',
"using_alias": r'''
using MyInt = int;
int main() { MyInt x = 42; return x; }
''',
"typedef_fnptr": r'''
typedef int (*FP)(int);
int f(int x) { return x; }
int main() { FP p = f; return p(42); }
''',
"lambda_this": r'''
struct C { int n; int run() { auto f = [this]() { return n; }; return f(); } };
int main() { C c; c.n = 42; return c.run(); }
''',
"multi_dim_array": r'''
int main() { int a[2][2] = {{40,1},{1,0}}; return a[0][0] + a[0][1] + a[1][0]; }
''',
}

import os
for name, code in probes.items():
    with open(f"audit/{name}.cpp", "w") as f:
        f.write(code.strip() + "\n")
print(len(probes), "probes generated")
