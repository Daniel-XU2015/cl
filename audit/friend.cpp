struct A { friend int get(const A& a); private: int v; public: A(int x):v(x){} };
int get(const A& a) { return a.v; }
int main() { A a(42); return get(a); }
