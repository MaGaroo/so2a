#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>

int overloaded(int value);
double overloaded(double value);
void throw_number(int value);

int main() {
    bool caught = false;
    try {
        throw_number(88);
    } catch (const std::runtime_error &error) {
        caught = std::string(error.what()) == "eighty-eight";
    }
    std::printf("cpp=%d/%.1f exception=%s\n", overloaded(7), overloaded(3.5),
                caught ? "caught" : "missed");
    return overloaded(7) == 12 && std::fabs(overloaded(3.5) - 7.0) < 0.001 &&
                   caught
               ? 0
               : 1;
}
