__attribute__((visibility("protected"))) int protected_value(void) {
    return 41;
}

__attribute__((visibility("hidden"))) int hidden_value(void) {
    return 42;
}

int public_value(void) {
    return hidden_value();
}
