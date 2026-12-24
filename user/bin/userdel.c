#include "../lib/tt.h"

int main(int argc, char **argv)
{
    if (argc != 2) {
        print("Kullanım: sudo userdel AD   (ev klasörü silinmez)\n");
        return 1;
    }
    int64_t result = SYS1(SYS_USER_REMOVE, argv[1]);
    if (result < 0) {
        return fail(argv[1], result);
    }
    printf("%s hesabı silindi; dosyaları /home/%s içinde duruyor.\n", argv[1], argv[1]);
    return 0;
}
