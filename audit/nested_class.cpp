struct A { struct B { int v; }; };
int main() { A::B b; b.v = 42; return b.v; }
