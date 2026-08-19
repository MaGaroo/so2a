#include <stdio.h>

int selected(void);

int main(void) {
    const int value = selected();
    printf("ifunc=%d\n", value);
    return value == 909 ? 0 : 1;
}
