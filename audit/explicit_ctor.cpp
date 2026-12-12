struct A { explicit A(int x) : v(x) {} int v; };
int main() { A a(42); return a.v; }
