#include "../lib/tt.h"
#include <ttos/version.h>

enum { LINE = 512, HISTORY = 32, WORDS = 32 };

static uint32_t line[LINE], history[HISTORY][LINE];
static size_t line_length, cursor, history_length[HISTORY], history_count;
static char prompt[TT_PATH_MAX + 96];
static struct tt_identity me;
static char home[TT_PATH_MAX];
static bool leaving;
static int exit_code;

static void encode(const uint32_t *from, size_t count, char *output)
{
    size_t size = 0;
    for (size_t i = 0; i < count; ++i) {
        size += utf8_encode(from[i], output + size);
    }
    output[size] = '\0';
}

static void redraw(void)
{
    char text[LINE * 4 + 1];
    encode(line, line_length, text);
    printf("\r%s", prompt);
    print(text);
    print("\033[K");
    if (cursor < line_length) {
        printf("\033[%luD", line_length - cursor);
    }
}

static void update_prompt(void)
{
    char folder[TT_PATH_MAX];
    size_t length = strlen(home);
    SYS2(SYS_GETCWD, folder, sizeof(folder));
    bool inside = length > 1 && strncmp(folder, home, length) == 0 && (folder[length] == '/' || folder[length] == '\0');
    snprintf(prompt, sizeof(prompt), "\033[1;32m%s@" TTOS_HOSTNAME "\033[0m:\033[1;34m%s%s\033[0m%s ",
             me.uid == 0 ? "root" : me.name, inside ? "~" : "", inside ? folder + length : folder,
             me.uid == 0 ? "#" : "$");
}

static void insert(uint32_t key)
{
    if (line_length + 1 < LINE / 2) {
        memmove(line + cursor + 1, line + cursor, (line_length - cursor) * sizeof(*line));
        line[cursor++] = key;
        ++line_length;
    }
}

/* Tek aday tamamlanır; birden çoksa ortak kısım yazılır ve adaylar listelenir. */
static void complete(void)
{
    char text[LINE * 4 + 1], folder[TT_PATH_MAX] = ".", match[TT_NAME_MAX] = "";
    encode(line, cursor, text);
    char *word = text;
    bool first = true;
    for (char *p = text; *p != '\0'; ++p) {
        if (*p == ' ') {
            word = p + 1;
            first = first && word == text + 1;
        }
    }
    const char *name = base_name(word);
    const char *folders[2] = { folder, NULL };
    if (name != word) {
        size_t length = (size_t)(name - word);
        if (word[0] == '~') {
            snprintf(folder, sizeof(folder), "%s%s", home, word + 1);
            folder[strlen(home) + length - 1] = '\0';
        } else if (length < sizeof(folder)) {
            strlcpy(folder, word, length + 1);
        }
    } else if (first) {
        folders[0] = "/bin";
        folders[1] = "/opt/bin";
    }
    size_t typed = strlen(name), common = 0;
    int count = 0;
    bool directory = false;
    for (int pass = 0; pass < 2; ++pass) {
        for (int f = 0; f < 2 && folders[f] != NULL; ++f) {
            struct tt_stat stat;
            for (uint32_t i = 0; SYS3(SYS_READDIR, folders[f], i, &stat) == 1; ++i) {
                if (strncmp(stat.name, name, typed) != 0) {
                    continue;
                }
                if (pass == 1) {
                    printf("%s%s  ", stat.name, stat.type == TT_DIRECTORY ? "/" : "");
                    continue;
                }
                if (count++ == 0) {
                    strlcpy(match, stat.name, sizeof(match));
                    common = strlen(match);
                    directory = stat.type == TT_DIRECTORY;
                }
                size_t same = 0;
                while (same < common && match[same] == stat.name[same]) {
                    ++same;
                }
                common = same;
            }
        }
        if (count <= 1 || common > typed) {
            break;
        }
        if (pass == 0) {
            print("\n");
        } else {
            print("\n");
        }
    }
    struct utf8_decoder decoder = { 0 };
    uint32_t codepoint;
    for (size_t i = typed; i < common; ++i) {
        if (utf8_decode(&decoder, (uint8_t)match[i], &codepoint)) {
            insert(codepoint);
        }
    }
    if (count == 1) {
        insert(directory ? '/' : ' ');
    }
}

static bool edit(void)
{
    size_t position = history_count;
    line_length = cursor = 0;
    redraw();
    for (;;) {
        uint32_t key = (uint32_t)SYS1(SYS_GETKEY, 0);
        if (key == '\r' || key == '\n') {
            print("\n");
            return true;
        }
        if (key == 0 || (key == 4 && line_length == 0)) {
            print("\n");
            return false;
        }
        if (key == 3) {
            print("^C\n");
            line_length = 0;
            return true;
        }
        if (key == '\t') {
            complete();
        } else if (key == 12) {
            print("\033[2J\033[H");
        } else if ((key == '\b' || key == 127) && cursor != 0) {
            memmove(line + cursor - 1, line + cursor, (line_length - cursor) * sizeof(*line));
            --cursor;
            --line_length;
        } else if (key == KEY_DELETE && cursor < line_length) {
            memmove(line + cursor, line + cursor + 1, (line_length - cursor - 1) * sizeof(*line));
            --line_length;
        } else if (key == KEY_LEFT && cursor != 0) {
            --cursor;
        } else if (key == KEY_RIGHT && cursor < line_length) {
            ++cursor;
        } else if (key == KEY_HOME || key == 1) {
            cursor = 0;
        } else if (key == KEY_END || key == 5) {
            cursor = line_length;
        } else if (key == 21) {
            line_length = cursor = 0;
        } else if (key == KEY_UP || key == KEY_DOWN) {
            size_t oldest = history_count > HISTORY ? history_count - HISTORY : 0;
            position = key == KEY_UP ? (position > oldest ? position - 1 : position)
                                     : (position < history_count ? position + 1 : position);
            line_length = position < history_count ? history_length[position % HISTORY] : 0;
            memcpy(line, history[position % HISTORY], line_length * sizeof(*line));
            cursor = line_length;
        } else if (key >= 32 && key < 0xe000 && key != 127) {
            insert(key);
        }
        redraw();
    }
}

static void help(void)
{
    static const char *const rows[][2] = {
        { "ls, cd, pwd", "klasörlerde gez" }, { "cat, edit", "dosya oku, dosya düzenle" },
        { "cp, mv, rm, mkdir, touch", "dosyalarla çalış" }, { "grep KELİME DOSYA", "dosyada ara" },
        { "ttpkg", "uygulama kur, kaldır, ara" }, { "sudo KOMUT", "komutu yönetici olarak çalıştır" },
        { "users, useradd, userdel", "kullanıcı hesapları" }, { "passwd", "parolanı değiştir" },
        { "ps, kill, free, cpus", "sistemin durumu" }, { "hfetch, credits", TTOS_SHORT_NAME " hakkında" },
        { "poweroff, reboot, exit", "kapat, yeniden başlat, çık" },
    };
    for (size_t i = 0; i < ARRAY_SIZE(rows); ++i) {
        printf("  \033[1;36m%-26s\033[0m %s\n", rows[i][0], rows[i][1]);
    }
    print("\nÇıktıyı dosyaya yaz: komut > dosya   Ekle: komut >> dosya   Arka planda: komut &\n");
}

static void execute(char **words, int count, char *raw)
{
    char path[TT_PATH_MAX], target[TT_PATH_MAX];
    int output = -1;
    bool background = false;
    if (count > 1 && strcmp(words[count - 1], "&") == 0) {
        words[--count] = NULL;
        background = true;
    }
    for (int i = 1; i + 1 < count; ++i) {
        bool append = strcmp(words[i], ">>") == 0;
        if (append || strcmp(words[i], ">") == 0) {
            strlcpy(target, words[i + 1], sizeof(target));
            output = (int)SYS2(SYS_OPEN, target, TT_WRITE | TT_CREATE | (append ? TT_APPEND : TT_TRUNCATE));
            if (output < 0) {
                fail(target, output);
                return;
            }
            words[i] = NULL;
            count = i;
        }
    }
    if (count == 0) {
        return;
    }
    const char *name = words[0];
    if (strcmp(name, "cd") == 0) {
        int64_t result = SYS1(SYS_CHDIR, count > 1 ? words[1] : home);
        if (result < 0) {
            fail(words[1], result);
        }
    } else if (strcmp(name, "exit") == 0 || strcmp(name, "logout") == 0) {
        leaving = true;
    } else if (strcmp(name, "help") == 0) {
        help();
    } else if (strcmp(name, "pwd") == 0) {
        SYS2(SYS_GETCWD, path, sizeof(path));
        printf("%s\n", path);
    } else if (find_command(name, path, sizeof(path))) {
        exit_code = run(path, (const char *const *)words, output, !background);
        if (exit_code < 0) {
            fail(name, exit_code);
        }
    } else if (SYS1(SYS_KERNEL_COMMAND, raw) != 0) {
        printf("%s: komut bulunamadı (yardım için: help)\n", name);
        exit_code = 127;
    }
    if (output >= 0) {
        SYS1(SYS_CLOSE, output);
    }
}

/* Boşluk ve tırnaklara göre böler; ";" komutları ayırır. */
static void run_text(char *text)
{
    static char storage[LINE * 4 + TT_PATH_MAX * 4];
    char *words[WORDS + 1], raw[256] = "";
    size_t used = 0;
    int count = 0;
    while (!leaving) {
        while (*text == ' ' || *text == '\t') {
            ++text;
        }
        if (*text == '\0' || *text == ';' || *text == '#') {
            words[count] = NULL;
            if (count != 0) {
                execute(words, count, raw);
            }
            if (*text != ';') {
                return;
            }
            ++text;
            count = 0;
            used = 0;
            raw[0] = '\0';
            continue;
        }
        if (count == WORDS || used + LINE + TT_PATH_MAX > sizeof(storage)) {
            print("satır çok uzun\n");
            return;
        }
        words[count++] = storage + used;
        if (*text == '~' && (text[1] == '/' || text[1] == ' ' || text[1] == '\0')) {
            strlcpy(storage + used, home, sizeof(storage) - used);
            used += strlen(home);
            ++text;
        }
        char quote = '\0';
        for (; *text != '\0' && (quote != '\0' || (*text != ' ' && *text != ';')); ++text) {
            if (quote == '\0' && (*text == '"' || *text == '\'')) {
                quote = *text;
            } else if (*text == quote) {
                quote = '\0';
            } else if (used + 1 < sizeof(storage)) {
                storage[used++] = *text;
            }
        }
        storage[used++] = '\0';
        size_t length = strlen(raw);
        snprintf(raw + length, sizeof(raw) - length, "%s%s", length != 0 ? " " : "", words[count - 1]);
    }
}

int main(int argc, char **argv)
{
    char text[LINE * 4 + 1];
    SYS1(SYS_IDENTITY, &me);
    home_path(home, sizeof(home));
    if (argc > 1) {
        char *script = load_file(argv[1], NULL);
        if (script == NULL) {
            return fail(argv[1], TT_ENOENT);
        }
        for (char *start = script; *start != '\0' && !leaving;) {
            char *end = start;
            while (*end != '\0' && *end != '\n') {
                ++end;
            }
            bool last = *end == '\0';
            *end = '\0';
            run_text(start);
            start = last ? end : end + 1;
        }
        return exit_code;
    }
    while (!leaving) {
        update_prompt();
        if (!edit()) {
            break;
        }
        if (line_length != 0) {
            memcpy(history[history_count % HISTORY], line, line_length * sizeof(*line));
            history_length[history_count++ % HISTORY] = line_length;
            encode(line, line_length, text);
            run_text(text);
        }
    }
    return 0;
}
