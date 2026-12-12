// v1.11: member-function lambda with explicit this capture.
struct Counter {
    int n;
    int run(int x) {
        auto f = [this](int y) { return n + y; };
        return f(x);
    }
};

int main() {
    Counter c;
    c.n = 40;
    return c.run(2);
}
