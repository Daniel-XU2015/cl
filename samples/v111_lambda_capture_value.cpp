// v1.11: [=] value capture of a local variable.
int main() {
    int base = 40;
    auto f = [=](int x) { return base + x; };
    return f(2);
}
