#include <stdio.h>

extern int versioned_value(void);
extern int versioned_value_v1(void);
__asm__(".symver versioned_value_v1,versioned_value@V1");

int main(void) {
    const int old_value = versioned_value_v1();
    const int current_value = versioned_value();
    printf("versions old=%d default=%d\n", old_value, current_value);
    return old_value == 101 && current_value == 202 ? 0 : 1;
}
