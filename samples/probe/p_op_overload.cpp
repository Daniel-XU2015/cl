struct Vec {
    int x;
    int operator+(int rhs) { return x + rhs; }
};
int main() {
    Vec v;
    v.x = 40;
    return v + 2;
}
