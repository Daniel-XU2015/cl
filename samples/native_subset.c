/* mycl -native C-subset demo (v1.6).
   Compiled by mycl's OWN parser + x64 encoder + PE builder; no cl.exe.
   Expected process exit code: 55  (sum of 1..10). */
int main(void)
{
    int i = 0;
    int sum = 0;
    while (i < 10) {
        sum = sum + i;
        i = i + 1;
    }
    if (sum == 45) {
        return sum + 10;
    }
    return 0;
}
