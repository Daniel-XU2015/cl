// v1.11: immediately invoked lambda.
int main() {
    return [](int x) { return x + 1; }(41);
}
