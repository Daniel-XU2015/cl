// v1.11: no-capture lambda and direct call.
int main() {
    auto add = [](int a, int b) { return a + b; };
    return add(40, 2);
}
