/* mycl pure backend: short-circuit && / ||, !, ++/--. */
int main(void)
{
    int a = 1;
    int b = 0;
    if (a && b) return 1;       /* false: b == 0 */
    if (!a || b) return 2;      /* false: a == 1 */
    if (a || b) {
        ++a;                    /* a = 2 */
        a++;                    /* a = 3, expression value 2 */
        return a + 39;          /* 42 */
    }
    return 3;
}
