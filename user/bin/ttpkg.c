#include "../lib/pkg.h"

static struct package packages[64];

static bool contains(const char *text, const char *part)
{
    size_t length = strlen(part);
    for (; *text != '\0'; ++text) {
        if (strncmp(text, part, length) == 0) {
            return true;
        }
    }
    return length == 0;
}

static void show(const char *query, bool installed_only)
{
    size_t count = pkg_list(packages, ARRAY_SIZE(packages));
    for (size_t i = 0; i < count; ++i) {
        const struct package *p = &packages[i];
        bool installed = p->installed[0] != '\0';
        if ((installed_only && !installed)
            || (!contains(p->name, query) && !contains(p->title, query) && !contains(p->description, query))) {
            continue;
        }
        printf("\033[1;36m%-10s\033[0m %-7s %s  %s\n", p->name, p->version,
               installed ? "\033[1;32mkurulu\033[0m" : "      ", p->description);
    }
}

int main(int argc, char **argv)
{
    char message[192];
    struct tt_identity me;
    const char *command = argc > 1 ? argv[1] : "";
    SYS1(SYS_IDENTITY, &me);
    if (strcmp(command, "list") == 0) {
        show("", true);
        return 0;
    }
    if (strcmp(command, "search") == 0) {
        show(argc > 2 ? argv[2] : "", false);
        return 0;
    }
    if (strcmp(command, "info") == 0 && argc == 3) {
        struct package p;
        if (!pkg_find(argv[2], &p)) {
            return fail(argv[2], TT_ENOENT);
        }
        printf("%s (%s)\n%s\nSürüm: %s\nBoyut: %lu KB\nDurum: %s\n", p.title, p.name, p.description, p.version,
               (p.size + 1023) / 1024, p.installed[0] != '\0' ? "kurulu" : "kurulu değil");
        return 0;
    }
    bool install = strcmp(command, "install") == 0, remove = strcmp(command, "remove") == 0;
    bool upgrade = strcmp(command, "upgrade") == 0;
    if (!upgrade && ((!install && !remove) || argc < 3)) {
        print("Kullanım:\n  ttpkg search [KELİME]\n  ttpkg list\n  ttpkg info PAKET\n"
              "  sudo ttpkg install PAKET...\n  sudo ttpkg remove PAKET...\n  sudo ttpkg upgrade\n");
        return 1;
    }
    if (me.uid != 0) {
        printf("Bunun için yönetici izni gerekir: sudo ttpkg %s ...\n", command);
        return 1;
    }
    int code = 0;
    if (upgrade) {
        size_t count = pkg_list(packages, ARRAY_SIZE(packages)), updated = 0;
        for (size_t i = 0; i < count; ++i) {
            if (packages[i].installed[0] != '\0' && strcmp(packages[i].installed, packages[i].version) != 0) {
                code |= pkg_install(packages[i].name, message, sizeof(message)) ? 0 : 1;
                printf("%s\n", message);
                ++updated;
            }
        }
        if (updated == 0) {
            print("Bütün paketler güncel.\n");
        }
        return code;
    }
    for (int i = 2; i < argc; ++i) {
        bool ok = install ? pkg_install(argv[i], message, sizeof(message))
                          : pkg_remove(argv[i], message, sizeof(message));
        printf("%s\n", message);
        code |= ok ? 0 : 1;
    }
    return code;
}
