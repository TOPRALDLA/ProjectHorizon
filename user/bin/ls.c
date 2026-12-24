#include "../lib/tt.h"

static const char *owner(uint32_t uid)
{
    static struct tt_user users[16];
    static int64_t count = -1;
    if (count < 0) {
        count = SYS2(SYS_USER_LIST, users, ARRAY_SIZE(users));
    }
    for (int64_t i = 0; i < count; ++i) {
        if (users[i].uid == uid) {
            return users[i].name;
        }
    }
    return uid == 0 ? "root" : "?";
}

int main(int argc, char **argv)
{
    bool detail = argc > 1 && strcmp(argv[1], "-l") == 0;
    const char *path = argc > (detail ? 2 : 1) ? argv[detail ? 2 : 1] : ".";
    struct tt_stat stat;
    int64_t result = SYS2(SYS_STAT, path, &stat);
    if (result == 0 && stat.type == TT_FILE) {
        printf("%s  %lu bayt\n", path, stat.size);
        return 0;
    }
    for (uint32_t i = 0; result >= 0 && (result = SYS3(SYS_READDIR, path, i, &stat)) == 1; ++i) {
        bool folder = stat.type == TT_DIRECTORY;
        if (detail) {
            char mode[11] = "-rwxrwxrwx";
            mode[0] = folder ? 'd' : '-';
            for (int bit = 0; bit < 9; ++bit) {
                mode[9 - bit] = (stat.mode & (1U << bit)) != 0 ? mode[9 - bit] : '-';
            }
            printf("%s %-10s %8lu  ", mode, owner(stat.uid), stat.size);
        }
        printf("%s%s%s\033[0m%s", folder ? "\033[1;34m" : (stat.mode & 0111) != 0 ? "\033[1;32m" : "",
               stat.name, folder ? "/" : "", detail ? "\n" : "  ");
    }
    if (!detail && result == 0) {
        print("\n");
    }
    return result < 0 ? fail(path, result) : 0;
}
