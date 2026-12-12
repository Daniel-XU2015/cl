struct Box
{
    int value;
    int get()
    {
        return value;
    }
};

int main(void)
{
    struct Box b;
    b.value = 42;
    return b.get();
}
