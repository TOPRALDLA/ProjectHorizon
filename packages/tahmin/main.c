#include "../../user/lib/tt.h"

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    uint32_t secret = random_number(100) + 1;
    char line[32];
    print("1 ile 100 arasında bir sayı tuttum. Çıkmak için Ctrl+D.\n");
    for (int tries = 1; read_line("Tahminin: ", line, sizeof(line), false) >= 0; ++tries) {
        uint64_t guess;
        if (!parse_u64(line, &guess)) {
            print("Bir sayı yaz.\n");
            --tries;
        } else if (guess == secret) {
            printf("Bildin! %d denemede buldun.\n", tries);
            return 0;
        } else {
            print(guess < secret ? "Daha büyük.\n" : "Daha küçük.\n");
        }
    }
    printf("Sayı %u idi.\n", secret);
    return 0;
}
