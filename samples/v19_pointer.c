int main(void)
{
    int x = 40;
    int *p = &x;
    *p = *p + 2;
    return x;
}
