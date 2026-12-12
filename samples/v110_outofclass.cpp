struct Box
{
    int value;
    int get();
};

int Box::get() const
{
    return value;
}

int main(void)
{
    Box b;
    b.value = 42;
    return b.get();
}
