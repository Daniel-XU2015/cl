enum class E { A = 40, B = 2 };
int main() { E e = E::B; return (int)e == 2 ? 42 : 1; }
