template <class T> requires (sizeof(T) == 4)
int f(T x) { return x; }
int main() { return f(42); }
