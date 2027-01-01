#include "engine.h"
#include <stdio.h>
#ifdef SECRET
#error Private definition escaped
#endif
int main(void) { printf("%d\n", BASE + SCALE * value()); }
