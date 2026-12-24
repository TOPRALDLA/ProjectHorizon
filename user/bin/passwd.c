#include "../lib/tt.h"

int main(int argc, char **argv)
{
    char old[64] = "", password[64], again[64];
    struct tt_identity me;
    SYS1(SYS_IDENTITY, &me);
    const char *name = argc > 1 ? argv[1] : me.name;
    if (me.uid != 0 && read_line("Şimdiki parola: ", old, sizeof(old), true) < 0) {
        return 1;
    }
    if (read_line("Yeni parola: ", password, sizeof(password), true) < 0
        || read_line("Yeni parola (tekrar): ", again, sizeof(again), true) < 0) {
        return 1;
    }
    if (strcmp(password, again) != 0) {
        print("Parolalar aynı değil.\n");
        return 1;
    }
    int64_t result = SYS3(SYS_USER_PASSWORD, name, old, password);
    if (result < 0) {
        return fail(name, result);
    }
    print("Parola değişti.\n");
    return 0;
}
