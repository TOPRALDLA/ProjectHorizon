#include "../lib/tt.h"

/* Satır düzenleyici: metni satır satır yazdırır, numarayla değiştirir. */

enum { MAX_LINES = 2000 };

static char *lines[MAX_LINES];
static size_t count;

static char *copy(const char *text)
{
    char *result = malloc(strlen(text) + 1);
    memcpy(result, text, strlen(text) + 1);
    return result;
}

static void load(char *text)
{
    while (*text != '\0' && count < MAX_LINES) {
        char *end = text;
        while (*end != '\0' && *end != '\n') {
            ++end;
        }
        bool last = *end == '\0';
        *end = '\0';
        lines[count++] = copy(text);
        text = last ? end : end + 1;
    }
}

static int64_t save(const char *path)
{
    size_t size = 0, used = 0;
    for (size_t i = 0; i < count; ++i) {
        size += strlen(lines[i]) + 1;
    }
    char *data = malloc(size + 1);
    for (size_t i = 0; i < count; ++i) {
        size_t length = strlen(lines[i]);
        memcpy(data + used, lines[i], length);
        data[used + length] = '\n';
        used += length + 1;
    }
    int64_t result = store_file(path, data, size, TT_TRUNCATE);
    free(data);
    return result;
}

int main(int argc, char **argv)
{
    char input[512];
    uint64_t number;
    if (argc != 2) {
        return fail("edit DOSYA", TT_EINVAL);
    }
    char *text = load_file(argv[1], NULL);
    if (text != NULL) {
        load(text);
    }
    for (size_t i = 0; i < count; ++i) {
        printf("\033[90m%4lu\033[0m ", i + 1);
        print(lines[i]);
        print("\n");
    }
    print("Sona satır eklemek için yaz. :3 metin = 3. satırı değiştir, :s 3 = sil, :k = kaydet ve çık, :q = çık\n");
    while (read_line("> ", input, sizeof(input), false) >= 0) {
        if (strcmp(input, ":q") == 0) {
            return 0;
        }
        if (strcmp(input, ":k") == 0) {
            int64_t result = save(argv[1]);
            if (result < 0) {
                fail(argv[1], result);
                continue;
            }
            printf("%lu satır kaydedildi.\n", count);
            return 0;
        }
        if (strncmp(input, ":s ", 3) == 0 && parse_u64(input + 3, &number) && number >= 1 && number <= count) {
            free(lines[number - 1]);
            memmove(&lines[number - 1], &lines[number], (count - number) * sizeof(*lines));
            --count;
            continue;
        }
        if (input[0] == ':') {
            char *space = input;
            while (*space != '\0' && *space != ' ') {
                ++space;
            }
            char *rest = *space != '\0' ? space + 1 : space;
            *space = '\0';
            if (parse_u64(input + 1, &number) && number >= 1 && number <= count) {
                free(lines[number - 1]);
                lines[number - 1] = copy(rest);
            } else {
                print("Anlaşılmadı.\n");
            }
        } else if (count < MAX_LINES) {
            lines[count++] = copy(input);
        }
    }
    return 0;
}
