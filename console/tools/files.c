/* What a computer makes of the game's files for the consoles:
 *     files convert <USRDIR> <folder>          see convert.c
 *     files pictures <USRDIR> <out.s> [...]    see pictures.c
 * A program of its own, as pictures.c has its own art.c: tools/kit.sh puts it with what makes the consoles' versions. */
#include <stdio.h>
#include <string.h>

int convert_main(int argc, char **argv);
int pictures_main(int argc, char **argv);

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "convert")) return convert_main(argc - 1, argv + 1);
    if (argc > 1 && !strcmp(argv[1], "pictures")) return pictures_main(argc - 1, argv + 1);
    fprintf(stderr, "files convert|pictures ...\n");
    return 2;
}
