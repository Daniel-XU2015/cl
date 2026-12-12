char buf[64];
int main() { int* p = new (buf) int(42); int r = *p; return r; }
