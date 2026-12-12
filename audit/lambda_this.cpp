struct C { int n; int run() { auto f = [this]() { return n; }; return f(); } };
int main() { C c; c.n = 42; return c.run(); }
