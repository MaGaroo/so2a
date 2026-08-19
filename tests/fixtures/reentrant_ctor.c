#include <unistd.h>

int ctor_callable(void) {
    return 66;
}

__attribute__((constructor)) static void call_export(void) {
    if (ctor_callable() == 66) {
        static const char message[] = "reentrant-ctor-ok\n";
        ssize_t ignored = write(STDOUT_FILENO, message, sizeof(message) - 1U);
        (void)ignored;
    }
}
