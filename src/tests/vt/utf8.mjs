// utf8.mjs -- test-vt's second script (B6 of plan-btop.md): UTF-8 output,
// as btop writes it. Each part says what it checks. The page's terminal and
// the desktop grid keep every character here (expect-utf8.txt); the c4pc
// console shows CP437's nearest (expect-utf8-c4pc.txt).
const E = '\x1b';
const u8 = s => Buffer.from(s, 'utf8').toString('latin1');   // a string's UTF-8 bytes, one char a byte
const parts = [
  // a box, its corners rounded, as btop draws its boxes, and a title
  `${E}[2J${E}[1;1H` + u8('╭──┐¹cpu┌──╮'),
  `${E}[2;1H` + u8('│ ⁴proc ²mem │'),
  `${E}[3;1H` + u8('├────┬─────┤'),
  `${E}[4;1H` + u8('╰────┴─────╯'),
  // braille, as btop's graphs: none, one dot, all eight, and some between
  `${E}[5;1H` + u8('⠀⠁⢸⣿⣀⡇⠉⣤'),
  // blocks, shades and quadrants (graph symbols "block" and "tty", meters)
  `${E}[6;1H` + u8('▀▁▂▃▄▅▆▇█▉▊▋▌▍▎▏▐░▒▓▔▕▖▗▘▙▚▛▜▝▞▟'),
  // the square of meters, triangles and arrows of the net and proc boxes
  `${E}[7;1H` + u8('■▲▼←↑→↓↵'),
  // Latin-1 as itself, and what a terminal has no glyph for as "?"
  `${E}[8;1H` + u8('ü°±· é'),
  // a character cut between writes: test-vt feeds three bytes (page) or
  // five (desktop) a time; and bytes that are not UTF-8, as Latin-1
  `${E}[9;1H` + u8('ab⣿cd⣿') + '\xe9t\xe9',
  // a character cut short by an escape: its byte as Latin-1
  `${E}[10;1H` + '\xc3' + `${E}[10;5Hx`,
  // the cursor after a full line of braille: 8 columns
  `${E}[11;1H` + u8('⣿⣿⣿⣿⣿⣿⣿⣿'),
];
export const script = parts.join('');
