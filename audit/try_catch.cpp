int main() { try { throw 42; } catch (int x) { return x; } return 1; }
