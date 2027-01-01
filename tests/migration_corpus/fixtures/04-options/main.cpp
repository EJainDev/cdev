#include <iostream>
#include "config.h"
int main() { std::cout << LABEL << (LOUD ? "!" : ".") << '\n'; }
