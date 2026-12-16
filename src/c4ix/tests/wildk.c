// wildk.c -- a program that writes over the kernel (test-c4ix-kdeath.sh): the
// kernel task's record, found in the kernel arena by its name and id, is given
// a pc at a word no machine has an opcode for. The kernel task is parked until
// the last program ends (sched.c, sched_run), so nothing shows until then: it
// wakes to shut the machine down and dies on an illegal opcode, the idle task
// already gone. Only without the MMU can a program do this.
#include "c4ix.h"

int main(int argc, char **argv) {
    struct task *t;
    int p, end;
    p = *(int *)C4IX_HEAP_BASE;
    end = p + 4 * 1024 * 1024;
    while (p < end) {
        t = (struct task *)p;
        if (t->id == 1 && t->state == TS_WAITING && t->wait_for == 0 && t->privs == PRIV_KERNEL && t->name[0] == 'k' &&
            t->name[1] == 'e' && t->name[2] == 'r' && t->name[3] == 'n' && t->name[4] == 'e' && t->name[5] == 'l' && !t->name[6]) {
            // the word is in the record, which stays: this program's memory is
            // another's by the time the kernel task wakes
            t->sv_a = 77777;
            t->sv_pc = (int)&t->sv_a;
            printf("wildk: the kernel task's record written over\n");
            return 0;
        }
        p = p + sizeof(int);
    }
    printf("wildk: no kernel task found\n");
    return 1;
}
