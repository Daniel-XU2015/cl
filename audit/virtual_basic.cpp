struct B { int v; virtual int get() { return v; } };
struct D : B { int get() { return v + 2; } };
int main() { D d; d.v = 40; B* p = &d; return p->get(); }
