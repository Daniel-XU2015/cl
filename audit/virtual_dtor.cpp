struct B { int v; virtual ~B() {} };
struct D : B { int w; };
int main() { B* p = new D; p->v = 42; int r = p->v; delete p; return r; }
