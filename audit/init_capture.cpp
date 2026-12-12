int main() { auto f = [x = 42]() { return x; }; return f(); }
