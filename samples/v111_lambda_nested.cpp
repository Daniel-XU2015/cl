// v1.11: nested lambdas capture through the outer closure.
int main() {
    int x = 40;
    auto outer = [=](int a) {
        auto inner = [=](int b) { return x + b; };
        return inner(a);
    };
    return outer(2);
}
