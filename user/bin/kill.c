#include "../lib/tt.h"

int main(int argc, char **argv)
{
    uint64_t pid;
    if (argc != 2 || !parse_u64(argv[1], &pid)) {
        return fail("kill PID", TT_EINVAL);
    }
    int64_t result = SYS1(SYS_KILL, pid);
    return result < 0 ? fail(argv[1], result) : 0;
}
