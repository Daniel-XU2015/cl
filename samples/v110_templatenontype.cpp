template <class T>
T addup(T a, T b)
{
    return a + b;
}

template <typename T, int N = 3>
struct Fixed {
    int data[N];
};

int main(void)
{
    Fixed<int, 4> f;
    f.data[0] = 40;
    f.data[1] = 2;
    int x = addup(f.data[0], f.data[1]);
    if (x != 42) return 1;
    return 42;
}
