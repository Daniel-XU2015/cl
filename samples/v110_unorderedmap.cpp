/* v1.10: std::unordered_map minimal lowering: size / empty. */
int main(void)
{
    std::unordered_map<int, int> m;
    if (!m.empty()) return 1;
    int n = m.size();
    if (n != 0) return 2;
    return 42;
}
