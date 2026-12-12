int main() { int* p = new int[42]; p[0] = 42; int r = p[0]; delete[] p; return r; }
