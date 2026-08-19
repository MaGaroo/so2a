#include <stdio.h>

int overridable(void) {
    return 77;
}

int ordinary_anchor(void);

int main(void) {
    printf("weak=%d anchor=%d\n", overridable(), ordinary_anchor());
    return overridable() == 77 && ordinary_anchor() == 20 ? 0 : 1;
}
