struct Point {
    int x;
    int y;
};

static char gbuf[8] = "1234567";

int main(void)
{
    int x = 3;
    char buf[16];
    int* p = nullptr;
    if (p) return 1;
    int a = sizeof(int);
    int b = sizeof x;
    int c = sizeof(buf);
    int d = sizeof(gbuf);
    int e = sizeof(struct Point);
    if (a != 4) return 2;
    if (b != 8) return 3;
    if (c != 128) return 4;
    if (d != 8) return 5;
    if (e != 16) return 6;
    if (true != 1) return 7;
    if (false != 0) return 8;
    return 42;
}
