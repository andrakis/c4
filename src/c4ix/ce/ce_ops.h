// ce_ops.h -- the opcodes, as the machine numbers and names them: written
// by tools/ce/ce-ops.mjs from src/c4bb/sim/devices.js (OPNAMES) and
// libjs/c4m.js (OP, hasOperand). Do not edit; test-ce-db checks it.

// the ROM's names, five bytes an opcode
static char *ce_opnames =
    "LEA ,IMM ,JMP ,JSR ,BZ  ,BNZ ,ENT ,ADJ ,LEV ,LI  ,LC  ,SI  ,SC  ,PSH ,"
    "OR  ,XOR ,AND ,EQ  ,NE  ,LT  ,GT  ,LE  ,GE  ,SHL ,SHR ,ADD ,SUB ,MUL ,"
    "DIV ,MOD ,OPEN,READ,CLOS,PRTF,MALC,FREE,MSET,MCMP,EXIT,PUTC,PUTS,RALC,"
    "MCPY,STRC,ITH ,_OPC,_BLT,_TRP,OPCD,_JMP,_ADJ,C4CF,C4CY,TIME,SIGH,SIGI,"
    "USLP,INFO,OPSL,C4IV,FLT ,JSRI,JSRS,JMPA,TLEV,DBG ,CPUI,CPUN,CPUS,CPUH,"
    "CAS ,XCHG,FADD,CWAI,CWAK,IPI ,LXI ,SXI ,TRAW,LDL ,LDG ,PSHL,PSHG,LEAP,"
    "IMMP,LIP ,ADDL,STL ,POPA,FPU ,LH  ,LHU ,SH  ,LSR ,LCU ,LW  ,LWU ,SW  ,"
    "SXW ,";
enum { CE_NOPS = 99 };
// '1' where an opcode takes an operand (a negative one does too, as c4m's
// `i <= ADJ` has it)
static char *ce_opmask = "111111110000000000000000000000000000000000000000000000000000011000000000000000011111100100000000000";
// the ones cedb treats apart
enum { CE_OP_LEA = 0, CE_OP_IMM = 1, CE_OP_JMP = 2, CE_OP_JSR = 3, CE_OP_BZ = 4, CE_OP_BNZ = 5, CE_OP_JSRI = 61, CE_OP_JSRS = 62, CE_OP_LDL = 79, CE_OP_PSHL = 81, CE_OP_LEAP = 83, CE_OP_STL = 87 };
