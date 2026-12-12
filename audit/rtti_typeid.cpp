#include <typeinfo>
struct B { virtual void f() {} };
int main() { B b; return typeid(b).name() ? 42 : 1; }
