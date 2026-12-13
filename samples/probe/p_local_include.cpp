#include "p_local_hdr.h"
#if defined(VALUE_FROM_HEADER)
#define FINAL_VALUE (VALUE_FROM_HEADER + 1)
#endif
int main(){return FINAL_VALUE;}
