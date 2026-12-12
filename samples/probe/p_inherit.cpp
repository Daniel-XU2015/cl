struct B { int v; };
struct D : B { int w; };
int main() {
    D d;
    d.v = 40;
    d.w = 2;
    return d.v + d.w;
}
