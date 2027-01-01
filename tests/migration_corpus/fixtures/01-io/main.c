#include <stdio.h>
int main(int argc, char **argv) {
    if (argc != 2) {
        fputs("missing name\n", stderr);
        return 7;
    }
    printf("hello [%s]\n", argv[1]);
    return 0;
}
