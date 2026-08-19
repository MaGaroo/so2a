#include <stdio.h>

int protected_value(void);
int public_value(void);

int main(void) {
    printf("visibility=%d/%d\n", protected_value(), public_value());
    return protected_value() == 41 && public_value() == 42 ? 0 : 1;
}
