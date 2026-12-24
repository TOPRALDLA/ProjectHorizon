#include "../lib/tt.h"

int main(int argc, char **argv)
{
    char target[TT_PATH_MAX];
    struct tt_stat stat;
    if (argc != 3) {
        return fail("mv KAYNAK HEDEF", TT_EINVAL);
    }
    strlcpy(target, argv[2], sizeof(target));
    if (SYS2(SYS_STAT, target, &stat) == 0 && stat.type == TT_DIRECTORY) {
        join_path(target, sizeof(target), argv[2], base_name(argv[1]));
    }
    int64_t result = SYS2(SYS_RENAME, argv[1], target);
    return result < 0 ? fail(argv[1], result) : 0;
}
