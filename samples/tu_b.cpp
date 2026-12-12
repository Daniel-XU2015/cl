/* translation unit B: main calls functions defined in tu_a. */
int add(int a, int b);
int scale(int x);

int main(void)
{
    int s = scale(21);
    return add(s, 0);   /* 42 */
}
