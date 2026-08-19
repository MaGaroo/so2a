int version_one(void) {
    return 101;
}

int version_two(void) {
    return 202;
}

__asm__(".symver version_one,versioned_value@V1");
__asm__(".symver version_two,versioned_value@@V2");
