// accel.mjs -- C4IX libc's string loops, handed to the host
// (plan-editors-speed, item 5; docs/accel.md 7): strlen, strchr, strrchr,
// strcmp, strncmp, memchr, strncasecmp and strcasecmp, each one instruction
// however long its string. c4pc has the same in C (src/c4pc/accel.c, the
// "c4str" module); libc (src/c4ix/libc/string.c) asks for them by this
// module's name (c4ix_accel.h, cs_find), so a libc newer than its machine
// gets 0 and runs its own loops, as every other machine does.
//
// Each gives what libc's loop gives, byte for byte: the same bytes read
// (none past the one that ends it), the same result, a pointer as the
// string's own address. They only read, so a page that faults part way
// runs the instruction again from its start.
export default function c4str({ reader, args }) {
  const lower = c => (c >= 65 && c <= 90 ? c + 32 : c);
  // CS_STRLEN (s): the bytes before the first 0
  function strlen(m) {
    const [s] = args(m, 1), rd = reader(m);
    let i = 0;
    while (rd((s + i) | 0)) i++;
    return i;
  }
  // CS_STRCHR (s, c): the first c & 255 (the 0 at the end included), or 0
  function strchr(m) {
    const [s, c0] = args(m, 2), rd = reader(m), c = c0 & 255;
    for (let i = 0; ; i++) {
      const b = rd((s + i) | 0);
      if (b === c) return (s + i) | 0;
      if (!b) return 0;
    }
  }
  // CS_STRRCHR (s, c): the last, or 0
  function strrchr(m) {
    const [s, c0] = args(m, 2), rd = reader(m), c = c0 & 255;
    let r = 0;
    for (let i = 0; ; i++) {
      const b = rd((s + i) | 0);
      if (b === c) r = (s + i) | 0;
      if (!b) return r;
    }
  }
  // CS_STRCMP (a, b): the difference of the first bytes that differ, or of the 0s
  function strcmp(m) {
    const [a, b] = args(m, 2), ra = reader(m), rb = reader(m);
    for (let i = 0; ; i++) {
      const x = ra((a + i) | 0), y = rb((b + i) | 0);
      if (!x || x !== y) return x - y;
    }
  }
  // CS_STRNCMP (a, b, n): the same within n; n below 0 compares the first bytes, as the loop does
  function strncmp(m) {
    let [a, b, n] = args(m, 3);
    const ra = reader(m), rb = reader(m);
    let i = 0;
    while (n > 0) {
      const x = ra((a + i) | 0), y = rb((b + i) | 0);
      if (!x || x !== y) break;
      i++; n--;
    }
    if (n === 0) return 0;
    return ra((a + i) | 0) - rb((b + i) | 0);
  }
  // CS_MEMCHR (s, c, n): the first c & 255 in n bytes, or 0
  function memchr(m) {
    const [s, c0, n] = args(m, 3), rd = reader(m), c = c0 & 255;
    for (let i = 0; i < n; i++) if (rd((s + i) | 0) === c) return (s + i) | 0;
    return 0;
  }
  // CS_STRNCASECMP (a, b, n): strncmp with A-Z as a-z (libc's tolower)
  function strncasecmp(m) {
    let [a, b, n] = args(m, 3);
    const ra = reader(m), rb = reader(m);
    let i = 0;
    while (n > 0) {
      const x = ra((a + i) | 0), y = rb((b + i) | 0);
      if (!x || lower(x) !== lower(y)) break;
      i++; n--;
    }
    if (n === 0) return 0;
    return lower(ra((a + i) | 0)) - lower(rb((b + i) | 0));
  }
  // CS_STRCASECMP (a, b)
  function strcasecmp(m) {
    const [a, b] = args(m, 2), ra = reader(m), rb = reader(m);
    for (let i = 0; ; i++) {
      const x = ra((a + i) | 0), y = rb((b + i) | 0);
      if (!x || lower(x) !== lower(y)) return lower(x) - lower(y);
    }
  }
  return [strlen, strchr, strrchr, strcmp, strncmp, memchr, strncasecmp, strcasecmp];
}
