#include "../lib/tt.h"

int main(int argc, char **argv)
{
    char full[48], password[64], again[64];
    bool admin = argc > 2 && strcmp(argv[1], "-a") == 0;
    struct tt_identity me;
    SYS1(SYS_IDENTITY, &me);
    if (argc != (admin ? 3 : 2)) {
        print("Kullanım: sudo useradd [-a] AD   (-a: yönetici)\n");
        return 1;
    }
    if (me.uid != 0) {
        return fail("useradd", TT_EPERM);
    }
    if (read_line("Ad soyad: ", full, sizeof(full), false) < 0
        || read_line("Yeni parola: ", password, sizeof(password), true) < 0
        || read_line("Yeni parola (tekrar): ", again, sizeof(again), true) < 0) {
        return 1;
    }
    if (strcmp(password, again) != 0) {
        print("Parolalar aynı değil.\n");
        return 1;
    }
    const char *name = argv[admin ? 2 : 1];
    int64_t result = SYS4(SYS_USER_ADD, name, full, password, admin);
    if (result < 0) {
        return fail(name, result);
    }
    printf("%s hesabı oluşturuldu.\n", name);
    return 0;
}
