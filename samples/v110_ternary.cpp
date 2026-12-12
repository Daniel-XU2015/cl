int pick(int x)
{
    return x > 0 ? x + 1 : 100 - x;
}

int main(void)
{
    int a = pick(5);
    int b = pick(-5);
    int c = 0 ? 7 : 9;
    if (a != 6) return 1;
    if (b != 105) return 2;
    if (c != 9) return 3;
    return 42;
}
