#include <iostream>
#include <optional>
extern "C" int product(int);
int main() {
    std::optional<int> x = product(5);
    std::cout << x.value() << '\n';
}
