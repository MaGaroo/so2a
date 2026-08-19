#include "basic.h"

#include <math.h>
#include <stdio.h>

static int callback(int value) {
    return value * 3;
}

__attribute__((constructor)) static void app_constructor(void) {
    if (constructor_value() != 73) {
        fprintf(stderr, "application constructor ran before embedded DSO initialization\n");
    }
}

int main(void) {
    struct so2a_pair pair = transform_pair((struct so2a_pair){2.5, 9}, 4.0);
    if (add(19, 23) != 42 ||
        many(1, 2, 3, 4, 5, 6, 7, 8) != 204 ||
        fabs(weighted(1.5, 2.0, 3.0) - 17.5) > 0.00001 ||
        fabs(pair.x - 10.0) > 0.00001 || pair.y != 20 ||
        sum_variadic(5, 1, 2, 3, 4, 5) != 15 ||
        call_callback(7, callback) != 29 || constructor_value() != 73) {
        return 1;
    }
    printf("abi-ok add=%d many=%ld double=%.1f pair=%.1f/%ld variadic=%d callback=%d ctor=%d\n",
           add(19, 23), many(1, 2, 3, 4, 5, 6, 7, 8),
           weighted(1.5, 2.0, 3.0), pair.x, pair.y,
           sum_variadic(5, 1, 2, 3, 4, 5), call_callback(7, callback),
           constructor_value());
    return 0;
}
