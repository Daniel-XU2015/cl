struct A { int v; A(int x) { v = x; } A() : A(42) {} };
int main() { A a; return a.v; }
