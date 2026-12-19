// ce-ops.mjs - src/c4ix/ce/ce_ops.h, the opcode table cedb decodes with,
// from the machine's own: the ROM's names (src/c4bb/sim/devices.js
// OPNAMES), the opcode numbers (libjs/c4m.js OP) and which opcodes take an
// operand (c4m.js hasOperand). libjs/c4r.js decodes with the same three, so
// cedb's listings are the static explorer's.
//
//   node tools/ce/ce-ops.mjs > src/c4ix/ce/ce_ops.h
//   node tools/ce/ce-ops.mjs --check src/c4ix/ce/ce_ops.h   (test-ce-db: 0 if it is what this writes)

import { readFileSync } from 'node:fs';
import { OP, INS_SIZE, hasOperand } from '../../libjs/c4m.js';
import { OPNAMES } from '../../src/c4bb/sim/devices.js';

export function opsHeader() {
  const mask = Array.from({ length: INS_SIZE }, (_, i) => (hasOperand(i) ? '1' : '0')).join('');
  if (!hasOperand(-1)) throw new Error('c4m.js: a negative opcode takes no operand; ce_hasop says it does');
  const names = OPNAMES.match(/.{1,70}/g).map(s => `    "${s}"`).join('\n');
  const want = ['LEA', 'IMM', 'JMP', 'JSR', 'BZ', 'BNZ', 'JSRI', 'JSRS', 'LDL', 'PSHL', 'LEAP', 'STL'];
  return `// ce_ops.h -- the opcodes, as the machine numbers and names them: written
// by tools/ce/ce-ops.mjs from src/c4bb/sim/devices.js (OPNAMES) and
// libjs/c4m.js (OP, hasOperand). Do not edit; test-ce-db checks it.

// the ROM's names, five bytes an opcode
static char *ce_opnames =
${names};
enum { CE_NOPS = ${INS_SIZE} };
// '1' where an opcode takes an operand (a negative one does too, as c4m's
// \`i <= ADJ\` has it)
static char *ce_opmask = "${mask}";
// the ones cedb treats apart
enum { ${want.map(n => `CE_OP_${n} = ${OP[n]}`).join(', ')} };
`;
}

if (process.argv[1] && process.argv[1].endsWith('ce-ops.mjs')) {
  const h = opsHeader();
  if (process.argv[2] === '--check') {
    const have = readFileSync(process.argv[3], 'latin1');
    if (have !== h) { console.error(`ce-ops: ${process.argv[3]} is not what tools/ce/ce-ops.mjs writes (run it again)`); process.exit(1); }
    console.log(`ce-ops: ${process.argv[3]} agrees with the machine's opcodes (${INS_SIZE})`);
  } else process.stdout.write(h);
}
