// v1.11: explicit by-reference capture must write through to the original.
int main() {
    int v = 40;
    auto f = [&v](int x) { v += x; return v; };
    f(2);
    return v;
}
