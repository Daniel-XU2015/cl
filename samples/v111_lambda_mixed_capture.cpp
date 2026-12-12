// v1.11: mixed default/value and explicit reference capture, three user args.
int main() {
    int k = 10;
    auto f = [=, &k](int a, int b, int c) { k += 1; return a + b + c + k; };
    return f(10, 10, 11);
}
