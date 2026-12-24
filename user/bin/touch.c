#include "../lib/tt.h"

int main(int argc, char **argv)
{
    int code = 0;
    for (int i = 1; i < argc; ++i) {
        int64_t result = store_file(argv[i], "", 0, TT_APPEND);
        code = result < 0 ? fail(argv[i], result) : code;
    }
    return code;
}
