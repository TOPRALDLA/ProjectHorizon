#include "../lib/tt.h"

static int64_t remove_tree(const char *path)
{
    struct tt_stat stat;
    int64_t result = SYS2(SYS_STAT, path, &stat);
    char child[TT_PATH_MAX];
    while (result == 0 && stat.type == TT_DIRECTORY && SYS3(SYS_READDIR, path, 0, &stat) == 1) {
        join_path(child, sizeof(child), path, stat.name);
        result = remove_tree(child);
        stat.type = TT_DIRECTORY;
    }
    return result == 0 ? SYS1(SYS_UNLINK, path) : result;
}

int main(int argc, char **argv)
{
    bool tree = argc > 1 && strcmp(argv[1], "-r") == 0;
    int code = argc < 2 ? fail("rm [-r] DOSYA", TT_EINVAL) : 0;
    for (int i = tree ? 2 : 1; i < argc; ++i) {
        int64_t result = tree ? remove_tree(argv[i]) : SYS1(SYS_UNLINK, argv[i]);
        code = result < 0 ? fail(argv[i], result) : code;
    }
    return code;
}
