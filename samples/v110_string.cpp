/* v1.10: std::string methods: length / size / empty / c_str. */
int main(void)
{
    std::string s = "hello";
    int a = s.length();
    int b = s.size();
    if (s.empty()) return 1;
    return a + b;   /* 5 + 5 = 10 */
}
