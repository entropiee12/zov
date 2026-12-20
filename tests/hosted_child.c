/* SPDX-License-Identifier: GPL-3.0-only */
#include <string.h>

/* Use a separate child so a bad argument vector can never start the parent. */
int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "exit-two") == 0)
        return 2;
    if (argc != 6 || strcmp(argv[1], "") != 0 ||
        strcmp(argv[2], "two words") != 0 || strcmp(argv[3], "a\"b") != 0 ||
        strcmp(argv[4], "tail\\") != 0 || strcmp(argv[5], "last") != 0)
        return 1;
    return 23;
}
