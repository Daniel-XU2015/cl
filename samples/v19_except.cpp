int main(void)
{
    int x = 0;
    try
    {
        x = 10;
        throw 42;
        x = 99;
    }
    catch (int e)
    {
        return e + x;
    }
    return 1;
}
