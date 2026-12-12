export module demo;

int main(void)
{
    std::string s = "hello";
    return s.length() + std::min(10, 20) - 5;
}
