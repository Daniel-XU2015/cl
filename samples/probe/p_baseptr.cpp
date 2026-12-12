// p_baseptr: base-class pointer to derived object must load the pointer value,
// not the struct's inline storage address (regression for isPtr && isStruct).
struct B { int v; int get() { return v; } };
struct D : B { int w; };
int main() {
    D d;
    d.v = 40;
    d.w = 2;
    B* p = &d;
    if (p->v != 40) return 1;
    return p->get();
}
