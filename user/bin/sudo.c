#include "../lib/tt.h"

int main(int argc, char **argv)
{
    char password[64], path[TT_PATH_MAX], line[256] = "";
    struct tt_identity me;
    SYS1(SYS_IDENTITY, &me);
    if (argc < 2) {
        print("Kullanım: sudo KOMUT\n");
        return 1;
    }
    if (me.uid != 0) {
        if (me.admin == 0) {
            printf("%s yönetici değil.\n", me.name);
            return 1;
        }
        char prompt[64];
        snprintf(prompt, sizeof(prompt), "%s için parola: ", me.name);
        if (read_line(prompt, password, sizeof(password), true) < 0) {
            return 1;
        }
        int64_t result = SYS1(SYS_ELEVATE, password);
        memset(password, 0, sizeof(password));
        if (result < 0) {
            print("Parola yanlış.\n");
            return 1;
        }
    }
    if (find_command(argv[1], path, sizeof(path))) {
        int code = run(path, (const char *const *)&argv[1], -1, true);
        return code < 0 ? fail(argv[1], code) : code;
    }
    for (int i = 1; i < argc; ++i) {
        size_t length = strlen(line);
        snprintf(line + length, sizeof(line) - length, "%s%s", length != 0 ? " " : "", argv[i]);
    }
    if (SYS1(SYS_KERNEL_COMMAND, line) != 0) {
        printf("%s: komut bulunamadı\n", argv[1]);
        return 127;
    }
    return 0;
}
