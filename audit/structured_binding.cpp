struct P { int a; int b; };
int main() { P p = {40, 2}; auto [x, y] = p; return x + y; }
