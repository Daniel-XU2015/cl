struct S { int v; };
int main() { S a; a.v = 42; S b = static_cast<S&&>(a); return b.v; }
