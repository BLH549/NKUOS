#include <ulib.h>
#include <stdio.h>

// Hints are visible before the first dispatch. Keep each worker CPU-bound.
int main(void)
{
    const unsigned burst[] = {12, 2, 6, 4};
    const unsigned weight[] = {1, 3, 4, 2};
    int pid[4];
    assert(fork_job(0, 1) < 0 && fork_job(1, 0) < 0);
    for (int i = 0; i < 4; i++) {
        pid[i] = fork_job(burst[i], weight[i]);
        assert(pid[i] >= 0);
        if (pid[i] == 0) {
            cprintf("job %d start\n", i);
            for (volatile unsigned j = 0; j < burst[i] * 2000000U; ++j)
                ;
            cprintf("job %d done\n", i);
            return i;
        }
    }
    for (int i = 0; i < 4; i++) {
        int status = -1;
        assert(waitpid(pid[i], &status) == 0 && status == i);
    }
    cprintf("schedbench pass.\n");
    return 0;
}
