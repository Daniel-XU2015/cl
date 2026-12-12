namespace math
{
    int add(int a, int b)
    {
        return a + b;
    }
}

using namespace math;
namespace m = math;

int main(void)
{
    return add(20, 22);
}
