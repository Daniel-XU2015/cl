int main(void)
{
    int x = 41;
    int &r = x;
    r = r + 1;
    return x;
}
