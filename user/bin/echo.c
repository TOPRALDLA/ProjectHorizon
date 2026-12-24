#include "../lib/tt.h"

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; ++i) {
        print(argv[i]);
        print(i + 1 < argc ? " " : "");
    }
    print("\n");
    return 0;
}
