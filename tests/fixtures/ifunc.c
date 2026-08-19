static int implementation(void) {
    return 909;
}

static void *resolve_selected(void) {
    return (void *)implementation;
}

int selected(void) __attribute__((ifunc("resolve_selected")));
