struct alignas(16) A { int v; };
int main() { A a; a.v = 42; return a.v; }
