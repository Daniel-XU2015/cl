struct B { int v; B(int x) { v = x; } };
struct D : B { using B::B; };
int main() { D d(42); return d.v; }
