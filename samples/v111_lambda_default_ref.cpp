// v1.11: [&] default reference capture.
int main() {
    int v = 40;
    auto f = [&](int x) { v += x; return v; };
    return f(2);
}
