#include "../lib/tt.h"

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    static struct tt_process list[128];
    int64_t count = SYS2(SYS_PROCESSES, list, ARRAY_SIZE(list));
    print("  PID   UID   İŞLEMCİ    BELLEK  AD\n");
    for (int64_t i = 0; i < count; ++i) {
        printf("%5u %5u %6lu ms %6lu KB  %s\n", list[i].pid, list[i].uid, list[i].cpu_ms,
               list[i].memory / 1024, list[i].name);
    }
    return count < 0 ? 1 : 0;
}
