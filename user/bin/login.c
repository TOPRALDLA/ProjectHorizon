#include "../lib/tt.h"
#include <ttos/version.h>

static bool ask_password(const char *prompt, char *password, size_t size)
{
    return read_line(prompt, password, size, true) >= 0;
}

/* Hiç hesap yokken metin terminalinden de ilk yönetici hesabı açılabilir. */
static void first_account(void)
{
    char name[32], full[48], password[64], again[64];
    print("\n" TTOS_SHORT_NAME "'a hoş geldin! İlk hesabı oluşturalım.\n");
    if (read_line("Ad soyad: ", full, sizeof(full), false) < 0
        || read_line("Kullanıcı adı [" TTOS_DEFAULT_USER "]: ", name, sizeof(name), false) < 0
        || !ask_password("Parola: ", password, sizeof(password))
        || !ask_password("Parola (tekrar): ", again, sizeof(again))) {
        return;
    }
    if (name[0] == '\0') {
        strlcpy(name, TTOS_DEFAULT_USER, sizeof(name));
    }
    if (strcmp(password, again) != 0) {
        print("Parolalar aynı değil.\n");
        return;
    }
    int64_t result = SYS4(SYS_USER_ADD, name, full, password, 1);
    if (result != 0) {
        printf("Hesap oluşturulamadı: %s. Ad küçük harf ve rakam, parola en az 4 karakter olmalı.\n",
               error_text(result));
    }
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    struct tt_user users[1];
    char name[32], password[64], home[TT_PATH_MAX];
    if (SYS2(SYS_USER_LIST, users, 1) == 0) {
        print("\nHazır. Hesap oluşturmak için Enter'a bas.\n");
        /* Hesap bu sırada masaüstünden de açılabilir. */
        while (SYS1(SYS_GETKEY, 1000) != '\n' && SYS2(SYS_USER_LIST, users, 1) == 0) {
        }
        if (SYS2(SYS_USER_LIST, users, 1) == 0) {
            first_account();
        }
        return 0;
    }
    print("\n\033[1;36m" TTOS_NAME "\033[0m\n");
    if (read_line("Kullanıcı adı: ", name, sizeof(name), false) <= 0
        || !ask_password("Parola: ", password, sizeof(password))) {
        return 0;
    }
    int64_t uid = SYS2(SYS_LOGIN, name, password);
    memset(password, 0, sizeof(password));
    if (uid < 0) {
        print("Kullanıcı adı ya da parola yanlış.\n");
        return 1;
    }
    home_path(home, sizeof(home));
    SYS1(SYS_CHDIR, home);
    printf("Hoş geldin, %s! Komutlar için help yaz.\n", name);
    const char *const shell[] = { "sh", NULL };
    return run("/bin/sh", shell, -1, true);
}
