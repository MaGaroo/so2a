_Thread_local int exported_tls = 23;

int read_tls(void) {
    return exported_tls;
}
