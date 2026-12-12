struct Pair
{
    int x;
    int y;
};

int main(void)
{
    struct Pair p;
    p.x = 17;
    p.y = 25;
    return p.x + p.y;
}
