#include <stdio.h>
int main(int argc, char **argv) {
    if (argc < 2) return 2;
    FILE *f = fopen(argv[1], "r");
    if (!f) return 3;
    int c;
    while ((c = fgetc(f)) != EOF) putchar(c);
    return fclose(f) != 0;
}
