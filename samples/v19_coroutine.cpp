int main(void)
{
    int x = 0;
    co_await x;
    co_yield 7;
    co_return 42;
}
