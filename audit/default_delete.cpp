struct A { int v; };
int main() { A* p = new A; p->v = 42; delete p; return 42; }
