struct A {
    int v;
    A(int x) { v = x; }
};
int main() {
    A a(42);
    return a.v;
}
