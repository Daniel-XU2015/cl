/* v1.10: range-based for over std::string (char elements). */
int main(void)
{
    std::string s = "abc";
    int n = 0;
    for (char c : s) {
        ++n;
    }
    return n + 39;   /* 3 + 39 = 42 */
}
