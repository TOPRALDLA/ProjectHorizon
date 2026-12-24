#include "../lib/tt.h"

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    struct tt_identity me;
    SYS1(SYS_IDENTITY, &me);
    printf("%s\n", me.uid == 0 ? "root" : me.name);
    return 0;
}
