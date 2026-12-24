#include "../../user/lib/tt.h"

int main(int argc, char **argv)
{
    print("  < ");
    for (int i = 1; i < argc; ++i) {
        printf("%s ", argv[i]);
    }
    print(argc < 2 ? "Uhu! >\n" : ">\n");
    print("     \\\n      \033[1;33m,___,\n      (O,O)\n      /)_)\n    ---\"-\"---\033[0m\n");
    return 0;
}
