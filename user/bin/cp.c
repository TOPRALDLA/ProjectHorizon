#include "../lib/tt.h"

int main(int argc, char **argv)
{
    char target[TT_PATH_MAX];
    struct tt_stat stat;
    size_t size;
    if (argc != 3) {
        return fail("cp KAYNAK HEDEF", TT_EINVAL);
    }
    strlcpy(target, argv[2], sizeof(target));
    if (SYS2(SYS_STAT, target, &stat) == 0 && stat.type == TT_DIRECTORY) {
        join_path(target, sizeof(target), argv[2], base_name(argv[1]));
    }
    char *data = load_file(argv[1], &size);
    if (data == NULL) {
        int64_t result = SYS2(SYS_OPEN, argv[1], TT_READ);
        return fail(argv[1], result < 0 ? result : TT_EISDIR);
    }
    int64_t result = store_file(target, data, size, TT_TRUNCATE);
    if (result == 0 && SYS2(SYS_STAT, argv[1], &stat) == 0) {
        SYS2(SYS_CHMOD, target, stat.mode);
    }
    return result < 0 ? fail(target, result) : 0;
}
