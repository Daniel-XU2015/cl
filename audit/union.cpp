union U { int i; char c[4]; };
int main() { U u; u.i = 42; return u.i; }
