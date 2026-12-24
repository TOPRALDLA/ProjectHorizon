#include "../lib/tt.h"

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    struct tt_user users[16];
    int64_t count = SYS2(SYS_USER_LIST, users, ARRAY_SIZE(users));
    for (int64_t i = 0; i < count; ++i) {
        printf("%-5u %-16s %-10s %s\n", users[i].uid, users[i].name, users[i].admin != 0 ? "yönetici" : "standart",
               users[i].full_name);
    }
    return 0;
}
