template <typename... Ts> int count(Ts... xs) { return sizeof...(xs); }
int main() { return 40 + count(1, 2); }
