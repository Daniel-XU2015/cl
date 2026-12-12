struct Node { int v; };
int main() {
    Node* p = new Node;
    p->v = 42;
    int r = p->v;
    delete p;
    return r;
}
