template <class T> struct Box { int v() { return 0; } };
template <> struct Box<int> { int v() { return 42; } };
int main() { Box<int> b; return b.v(); }
