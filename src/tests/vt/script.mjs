// script.mjs -- test-vt's one script of escape sequences (README.md here):
// every sequence the c4ix terminfo entry names, each leaving its mark on
// the screen, so that the final screen shows each one worked. expect.txt
// is that screen. Built from these parts so each can say what it checks;
// test-vt.mjs writes the bytes out for the emulators that read a file.

const E = '\x1b', C = '\x1b[';
const at = (r, c) => `${C}${r};${c}H`;

export const parts = [
  // the screen cleared, the cursor home; a title and a directory told to the
  // terminal (OSC, ended by BEL and by ESC \), dropped
  ['clear', `${C}2J${C}H` + 'vt test: ' + `${E}]0;a title\x07` + 'the c4ix' + `${E}]7;file://host/dir${E}\\` + ' set'],
  // a scroll region of rows 3 to 6: lines written into it scroll it at its
  // foot (a5 pushes a1 out), and rows 2 and 7 stay where they are
  ['region', at(2, 1) + 'above the region' + at(7, 1) + 'below the region' +
             `${C}3;6r` + at(3, 1) + 'a1\na2\na3\na4\na5'],
  // ESC M at the region's head scrolls it down (a5 goes); CSI S and T
  // scroll it up two and down one; then the region is the screen again
  ['index', at(3, 1) + `${E}M` + 'r0' + `${C}2S${C}1T` + at(6, 1) + 's6' + `${C}r`],
  // CSI L puts two lines in at row 10 (the cursor to its start: I1 lands
  // in column 1), CSI M takes row 13 out
  ['lines', at(9, 1) + 'L1' + at(10, 1) + 'L2' + at(11, 1) + 'L3' + at(12, 1) + 'L4' +
            at(10, 5) + `${C}2L` + 'I1' + at(13, 1) + `${C}M`],
  // CSI @ puts two blanks in, CSI P takes a character out, CSI X blanks three
  ['chars', at(16, 1) + 'abcdefghij' + at(16, 3) + `${C}2@` + at(16, 1) + `${C}P` + at(16, 5) + `${C}3X`],
  // ESC 7 / ESC 8, and CSI s / CSI u, bring the cursor back
  ['save', at(18, 10) + `${E}7` + at(1, 1) + `${E}8` + 'X' + at(18, 20) + `${C}s` + at(5, 5) + `${C}u` + 'Y'],
  // the alternate screen: written on, a cursor saved there (its own: ESC 7),
  // then left; the main screen and its cursor (after "main") come back
  ['alt', at(19, 1) + 'main' + `${C}?1049h` + `${C}H` + 'ALTERNATE' + at(10, 10) + `${E}7` + 'more alt' + `${C}?1049l` + '+back'],
  // underlined blanks, as vim shows a tab with SpaceHi: red, then yellow; and
  // plain again
  ['underline', at(17, 1) + `${C}31;4m` + '   ' + `${C}33m` + ' ' + `${C}24m` + ' .' + `${C}4m${C}0m` + ' '],
  // DEC's line drawing, and back to ASCII for " box"
  ['acs', at(20, 1) + `${E}(0lqwqk${E}(B box` + at(21, 1) + `${E}(0x x x${E}(B` +
          at(22, 1) + `${E}(0mqvqj${E}(B` + at(22, 7) + `${E}(0tqnqu${E}(B`],
  // autowrap off: the last column is written over (9 ends there); on: the
  // fourth character wraps to the next row
  ['wrap', `${C}?7l` + at(23, 75) + '123456789' + `${C}?7h` + at(24, 78) + 'abcd' + at(25, 3) + 'end'],
  // the last cell: the wrap waits for another character, so nothing
  // scrolls, and the cursor reports the last cell
  ['report', at(25, 80) + 'Q' + `${C}6n`],
  // cursor keys as ESC O A, the cursor hidden, and left at row 1, column 40
  ['modes', `${C}?1h${C}?25l` + at(1, 40)],
];

export const script = parts.map(p => p[1]).join('');
