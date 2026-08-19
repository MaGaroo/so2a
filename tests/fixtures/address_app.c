#define _GNU_SOURCE 1
#include "basic.h"

#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    void *lookup = dlsym(RTLD_DEFAULT, "add");
    Dl_info information = {0};
    if (lookup == NULL || dladdr((void *)add, &information) == 0) {
        return 1;
    }
    const int same = lookup == (void *)add;
    printf("pointer-default=%s dladdr=%s\n", same ? "proxy" : "implementation",
           information.dli_fname != NULL ? information.dli_fname : "(none)");
    return 0;
}
