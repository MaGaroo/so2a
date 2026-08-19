#include <stdio.h>

int ctor_callable(void);

int main(void) {
    printf("ctor-call=%d\n", ctor_callable());
    return ctor_callable() == 66 ? 0 : 1;
}
