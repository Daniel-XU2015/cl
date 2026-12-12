struct A { int v; int get() const { return v; } };
int main() { A a; a.v = 42; return a.get(); }
