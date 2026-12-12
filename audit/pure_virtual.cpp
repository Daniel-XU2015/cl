struct B { int v; virtual int get() = 0; };
struct D : B { int get() { return v; } };
int main() { D d; d.v = 42; B* p = &d; return p->get(); }
