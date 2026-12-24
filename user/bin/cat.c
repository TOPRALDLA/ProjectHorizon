#include "../lib/tt.h"

int main(int argc, char **argv)
{
    int code = 0;
    for (int i = 1; i < argc; ++i) {
        char buffer[4096];
        int64_t fd = SYS2(SYS_OPEN, argv[i], TT_READ), size = fd;
        while (fd >= 0 && (size = SYS3(SYS_READ, fd, buffer, sizeof(buffer))) > 0) {
            SYS3(SYS_WRITE, 1, buffer, size);
        }
        if (fd >= 0) {
            SYS1(SYS_CLOSE, fd);
        }
        if (size < 0) {
            code = fail(argv[i], size);
        }
    }
    return code;
}
