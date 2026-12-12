/* translation unit A: defines a global function used by tu_b. */
int add(int a, int b)
{
    return a + b;
}

int scale(int x)
{
    return add(x, x);   /* call within the same TU */
}
