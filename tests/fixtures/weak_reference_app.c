#include <stdio.h>

extern int side_effect_anchor(void) __attribute__((weak));

int main(void) {
    printf("weak-reference=%s\n", side_effect_anchor == 0 ? "unresolved" : "resolved");
    return side_effect_anchor == 0 ? 0 : 1;
}
