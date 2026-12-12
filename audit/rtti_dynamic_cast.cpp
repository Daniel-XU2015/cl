struct B { virtual void f() {} };
struct D : B { int x; };
int main() { D d; d.x = 42; B* b = &d; D* p = dynamic_cast<D*>(b); return p ? p->x : 1; }
