/* v1.10: std::unique_ptr minimal lowering: get / reset / null state. */
int main(void)
{
    std::unique_ptr<int> p;
    if (p.get() != 0) return 1;   /* fresh unique_ptr is null */
    p.reset();
    if (p.get() != 0) return 2;
    return 42;
}
