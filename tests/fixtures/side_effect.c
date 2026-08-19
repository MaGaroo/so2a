#include <unistd.h>

__attribute__((constructor)) static void announce(void) {
    static const char message[] = "embedded-side-effect\n";
    ssize_t ignored = write(STDOUT_FILENO, message, sizeof(message) - 1U);
    (void)ignored;
}

int side_effect_anchor(void) {
    return 1;
}

__attribute__((destructor)) static void announce_shutdown(void) {
    static const char message[] = "embedded-destructor\n";
    ssize_t ignored = write(STDOUT_FILENO, message, sizeof(message) - 1U);
    (void)ignored;
}
