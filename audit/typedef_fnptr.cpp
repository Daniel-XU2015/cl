typedef int (*FP)(int);
int f(int x) { return x; }
int main() { FP p = f; return p(42); }
