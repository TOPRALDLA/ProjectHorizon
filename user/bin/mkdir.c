#include "../lib/tt.h"

int main(int argc, char **argv)
{
    int code = argc < 2 ? fail("mkdir KLASÖR", TT_EINVAL) : 0;
    for (int i = 1; i < argc; ++i) {
        int64_t result = SYS2(SYS_MKDIR, argv[i], 0755);
        code = result < 0 ? fail(argv[i], result) : code;
    }
    return code;
}
