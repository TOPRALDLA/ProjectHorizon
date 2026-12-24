#include "../lib/tt.h"

int main(int argc, char **argv)
{
    int found = 1;
    if (argc < 3) {
        return fail("grep KELİME DOSYA", TT_EINVAL);
    }
    size_t length = strlen(argv[1]);
    for (int i = 2; i < argc; ++i) {
        char *data = load_file(argv[i], NULL);
        if (data == NULL) {
            fail(argv[i], TT_ENOENT);
            continue;
        }
        for (char *start = data; *start != '\0';) {
            char *end = start;
            bool match = false;
            for (; *end != '\0' && *end != '\n'; ++end) {
                match = match || strncmp(end, argv[1], length) == 0;
            }
            if (match) {
                SYS3(SYS_WRITE, 1, start, end - start);
                print("\n");
                found = 0;
            }
            start = *end != '\0' ? end + 1 : end;
        }
        free(data);
    }
    return found;
}
