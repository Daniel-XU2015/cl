/* mycl pure backend: for / break / continue / compound assignment. */
int main(void)
{
    int sum = 0;
    for (int i = 0; i < 10; ++i) {
        if (i == 3) continue;
        if (i == 8) break;
        sum += i;
    }
    return sum + 27; /* 0+1+2+4+5+6+7 = 25; +27 = 52 */
}
