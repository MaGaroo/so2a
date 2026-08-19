#include <stdio.h>

int ambiguous_entry(void);

int main(void) {
    printf("notype=%d\n", ambiguous_entry());
    return ambiguous_entry() == 31 ? 0 : 1;
}
