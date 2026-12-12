// messy.cpp - deliberately ugly code to demo `mycl -format`
#include <cstdio>
#include <vector>
#include <string>

#define MAX 100
int old_style(int a, int b)
{
    if (a > b)
    {
        return a;
    }
    else
    {
        return b;
    }
}
class Shape
{
public:
    Shape(int w, int h) : m_w(w), m_h(h)
    {
    }
    virtual ~Shape()
    {
    }
    virtual int area() const
    {
        return m_w * m_h;
    }
protected:
    int m_w, m_h;
};
class Rect : public Shape
{
public:
    Rect(int w, int h) : Shape(w, h)
    {
    }
    int area() const override
    {
        switch (m_w)
        {
        case 0:
            return 0;
        default:
            return m_w * m_h;
        }
    }
private:
    int m_extra;
};
enum class Color
{
    Red, Green = 5, Blue
};
int process(const std::vector<int>& v, int* out)
{
    int total = 0;
    for (size_t i = 0; i < v.size(); ++i)
    {
        total += v[i];
        if (total > MAX)
        {
            total = MAX;
            break;
        }
    }
    *out = total;
    return total;
}
template <class T>
T bigger(T a, T b)
{
    return a < b ? b : a;
}
int main(int argc, char** argv)
{
    int* p = nullptr;
    int& r = *new int(5);
    std::vector<int> numbers{1,
        2,
        3,
        4,
        5,
        6,
        7,
        8,
        9,
        10,
        11,
        12,
        13,
        14,
        15,
        16,
        17,
        18,
        19,
        20,
        21,
        22,
        23,
        24,
        25,
        26,
        27,
        28,
        29,
        30
    };
    int t = 0;
    process(numbers, &t);
    Color c = Color::Green;
    do
    {
        t--;
    } while (t > 997);
    if (argc > 1 && argv[1] != nullptr)
    {
        printf("hello %s\n", argv[1]);
    }
    printf("total=%d area=%d bigger=%d\n", t, Rect(3, 4).area(), bigger<int>(1, 2));
    delete &r;
    delete p;
    return 0;
}
