struct A { static int s; };
int A::s = 42;
int main() { return A::s; }
