#include "basic.h"

#include <stdarg.h>

static int initialized;

__attribute__((constructor)) static void initialize_fixture(void) {
    initialized = 73;
}

int add(int a, int b) {
    return a + b;
}

long many(long a, long b, long c, long d, long e, long f, long g, long h) {
    return a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f + 7 * g + 8 * h;
}

double weighted(double a, double b, double c) {
    return a + 2.0 * b + 4.0 * c;
}

struct so2a_pair transform_pair(struct so2a_pair value, double scale) {
    struct so2a_pair result = {value.x * scale, value.y + 11};
    return result;
}

int sum_variadic(int count, ...) {
    int result = 0;
    va_list arguments;
    va_start(arguments, count);
    for (int i = 0; i < count; ++i) {
        result += va_arg(arguments, int);
    }
    va_end(arguments);
    return result;
}

int call_callback(int value, int (*callback)(int)) {
    return callback(value) + add(value, 1);
}

int constructor_value(void) {
    return initialized;
}
