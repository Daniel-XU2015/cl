struct A { int v; A(int x) { v = x; } A(const A& o) { v = o.v; } };
int main() { A a(42); A b(a); return b.v; }
