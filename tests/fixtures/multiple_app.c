#include <stdio.h>

int x_value(void);
int y_value(void);

int main(void) {
    printf("multiple=%d\n", x_value() + y_value());
    return x_value() + y_value() == 700 ? 0 : 1;
}
