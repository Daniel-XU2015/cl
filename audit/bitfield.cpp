struct A { unsigned a : 4; unsigned b : 4; };
int main() { A x; x.a = 2; x.b = 40; return x.a + x.b; }
