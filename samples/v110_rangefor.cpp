/* v1.10: iterator / range-based for lowering.
   `for (TYPE x : RANGE)` lowers to an index loop using RANGE.size()/RANGE[i]. */
int main(void)
{
    std::vector<int> v;
    v.push_back(2);
    v.push_back(3);
    v.push_back(5);
    int sum = 0;
    for (int x : v) {
        sum += x;
    }
    return sum;   /* 2+3+5 = 10 */
}
