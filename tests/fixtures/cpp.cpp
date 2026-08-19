#include <stdexcept>

int overloaded(int value) {
    return value + 5;
}

double overloaded(double value) {
    return value * 2.0;
}

void throw_number(int value) {
    throw std::runtime_error(value == 88 ? "eighty-eight" : "unexpected");
}
