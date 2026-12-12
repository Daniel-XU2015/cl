/* v1.10: std::vector minimal lowering: push_back / size / capacity / empty / clear. */
int main(void)
{
    std::vector<int> v;
    v.push_back(10);
    v.push_back(32);
    int n = v.size();
    int c = v.capacity();
    if (v.empty()) return 1;
    v.clear();
    if (!v.empty()) return 2;
    return n + c;   /* 2 + 8 = 10 */
}
