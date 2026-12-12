template <class... Ts> int sum(Ts... xs) { return (xs + ... + 0); }
int main() { return sum(40, 2); }
