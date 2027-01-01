#include "tinyxml2.h"
#include <iostream>
int main() {
    tinyxml2::XMLDocument doc;
    if (doc.Parse("<n>42</n>") || !doc.RootElement()) return 1;
    std::cout << "XML " << doc.RootElement()->IntText() << '\n';
}
