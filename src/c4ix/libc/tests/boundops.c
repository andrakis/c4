// boundtest's other half, compiled WITHOUT -fno-builtin, as libc's
// opcodes.c is: here printf and puts are the VM's opcodes, which the kernel
// serves for a program behind protected mode (sys.c sys_pmviolation), and
// the stack and frame pointers can be put where no program's would be.

int op_printf(char *f, int v, int *n) { return *n = printf(f, v); }
void op_free(int p) { free((char *)p); }

// the stack pointer WORDS away, and the processor kept busy there without
// touching it, until a signal comes
void op_adjust_spin(int words) {
    __c4_adjust(words);
    while (1) ;
}
// ... and an opcode that takes its argument from it
void op_adjust_puts(int words) {
    __c4_adjust(words);
    puts("");
}

// vfork (SYS_VFORK) with the frame pointer at BP: op_bp changes the one its
// caller gets back, which is put right again after
static int op_saved, op_result;
static int op_bp(int bp) {
    int *f, was;
    f = &bp - 2;
    was = *f;
    *f = bp;
    return was;
}
int op_vfork_at(int bp) {
    op_saved = (int)(&bp - 2);
    op_bp(bp);
    op_result = __c4_opcode(232);
    op_bp(op_saved);
    return op_result;
}
