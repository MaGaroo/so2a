#include "basic.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

static void *thread_main(void *unused) {
    (void)unused;
    return (void *)(long)add(20, 22);
}

int main(void) {
    pthread_t thread;
    void *result = NULL;
    if (pthread_create(&thread, NULL, thread_main, NULL) != 0 ||
        pthread_join(thread, &result) != 0 || (long)result != 42) {
        return 1;
    }
    pid_t child = fork();
    if (child < 0) {
        return 2;
    }
    if (child == 0) {
        _exit(add(40, 2) == 42 ? 0 : 3);
    }
    int status = 0;
    if (waitpid(child, &status, 0) != child || !WIFEXITED(status) ||
        WEXITSTATUS(status) != 0) {
        return 4;
    }
    puts("fork-thread-ok");
    return 0;
}
