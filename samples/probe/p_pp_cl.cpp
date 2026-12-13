#ifndef VALUE
#define VALUE 7
#endif

#define ADD(a, b) ((a) + (b))

#ifdef USE_TEN
#undef VALUE
#define VALUE 10
#endif

#if defined(NEGATIVE) && !defined(OFF)
#define SHIFT -1
#else
#define SHIFT 0
#endif

int main() {
    return ADD(VALUE, SHIFT) == 7 ? 0 : 1;
}
