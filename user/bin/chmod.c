#include "../lib/tt.h"

int main(int argc, char **argv)
{
    uint32_t mode = 0;
    if (argc != 3) {
        return fail("chmod 755 DOSYA", TT_EINVAL);
    }
    for (const char *p = argv[1]; *p != '\0'; ++p) {
        if (*p < '0' || *p > '7') {
            return fail(argv[1], TT_EINVAL);
        }
        mode = mode * 8 + (uint32_t)(*p - '0');
    }
    int64_t result = SYS2(SYS_CHMOD, argv[2], mode & 0777);
    return result < 0 ? fail(argv[2], result) : 0;
}
