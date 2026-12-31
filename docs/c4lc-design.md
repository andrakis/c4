# c4lc — a C compiler written in c4sp Lisp

c4lc is a ground-up replacement for c4cc's frontend and code generator,
written in the c4sp Lisp dialect. It targets the same C4 subset and the
same .c4r output format, but is built around an AST instead of c4cc's
single-pass token-to-opcode emission.

Status: the original roadmap, L0–L6, is done. c4lc compiles the full
c4cc subset with identical behavior, optimizes at tree level and via
the peephole passes in one process (-O), compiles the interpreter it
runs on AND the C4KE kernel AND the c4m VM — all three drop-in
replacements, all smaller and never slower than their c4cc twins
(§11) — and compiles inside C4KE with the kernel executing the
result from memory. See §10 for the milestones.

Beyond that roadmap, c4lc is now the compiler for **C4IX**
(docs/c4ix-design.md), which drives the post-c4cc language work: L7
(DONE) adds structs, unions, typedef, `.`/`->` member access with
struct-size pointer arithmetic, `do/while`, all ten compound
assignment operators, and block-scoped declarations with full
expression initializers — differentially tested against gcc, since
c4cc cannot compile any of it (src/tests/c4lc_l7.c). L8 (DONE) adds
object mode: `c4lc -c` emits .c4o units whose undefined prototypes
are extern symbols with SYMBOL-typed patches, resolved by c4rlink —
interoperable with c4cc objects in the same link. X0 (the first
C4IX boot) is DONE on this toolchain; L9, a native preprocessor,
came next (§10).

Status 2026-09-30: L9 (preprocessor), L10 (`-conforming` escapes) and
L11 (constant expressions in enums) are DONE too (§10). Since then c4lc
has gained three opt-in code-generation flags, `-mcisc`, `-mfuse` and
`-minline`, and four fixes from 2026-09-07 to 09-10 (§10, "Beyond
L11"). c4lc now builds C4IX, C4DOS, `c4sp.c4r`, c4mp, c4or1k, c4tui and
the 32-bit c4th. How an image is built from units is in §13.

Since 2026-10: the integer types and qualifiers (M4, §14), what the C
Busybox needs (M7b, §10), `long long` in two words on a 32-bit target
(M8, §14.7), `float` and `double` (docs/c4-float.md, which tracks
that work and its limits), and what Wolfenstein 3D needed: arrays of
arrays, C's struct layout, a struct by value and the rest (M9, §14.8).

Status 2026-11-21. Since M9: Doom (M10, §14.9), a typedef of an array
(M11, §14.10), OpenTyrian (M12, §14.11), Rise of the Triad (M13, §14.12)
and Simon Tatham's Puzzles (§14.13); `-fpic` and `-fno-builtin` for
C4IX's shared libc (2026-10-19); source maps with `-g` (§15,
2026-10-24); `-mfpu` (docs/c4-float.md, 2026-11-05); initialised locals
from a template (§14.14, 2026-11-11); globals defined more than once
(§13.1, 2026-11-13); `LH LHU SH LSR LCU` in place of the 16-bit
helpers (docs/c4-16bit.md, 2026-11-13); and bit-fields, by gcc's layout
and by `-mms-bitfields` (§14.15, 2026-11-27); an exact `int32_t` at 64
bits and C's types for `-conforming` literals (§14.19, 2026-12-13, for
Dropbear's post-quantum key exchanges). Since 2026-11-17 the host's
builds run c4lc compiled by c4sc (`c4sc-host`, `c4sc-host32`;
docs/c4sc-design.md), and an error ends that compiler with exit 1
(2026-11-18). `test-c4lc` still runs the Lisp.

## 1. Why

c4cc inherits c4's architecture: one pass, no AST, code emitted while
parsing. Every recent feature fought that shape — global initializers
needed a declarator re-lex, local initializers a side buffer of LINIT
records, `switch` a body-first parse with placeholder stacks, `break` a
shared patch stack. A tree-based compiler dissolves all of these: parse
everything into an AST, then walk it.

What Lisp buys specifically:

- **The AST is just data.** S-expressions print, diff, and round-trip
  through the c4sp reader for free. Golden-file tests of the parser cost
  nothing.
- **The optimizer imports.** c4opt.lisp already speaks the labelled
  instruction-list form that c4r.lisp decodes/encodes. c4lc emits that
  form directly, so `-O` is `(c4opt:optimize ...)` in-process — no .c4r
  intermediate, no separate tool.
- **Tree-level optimization becomes possible.** Constant folding across
  expressions, dead-function elimination, inlining — things a peephole
  pass over flat opcodes cannot see.
- **Extension is cheap.** New statement forms are new cases in a
  dispatch, not surgery inside a 2000-line expr() with dual emission
  streams.

## 2. Measured feasibility (2026-08-03)

The real L0 lexer over all of src/c4cc/c4cc.c (75,651 bytes, 14,981
tokens, full token-list construction):

| host                          | time    |
|-------------------------------|---------|
| native c4sp (gcc -O0)         | 0.67 s  |
| c4sp.c4r under c4m            | 40.9 s  |

So native compiles of large files will take seconds; fully self-hosted
compiles (c4lc on c4sp.c4r on c4m) will take minutes for c4cc-sized
inputs and seconds for typical test programs. Acceptable; mitigations in
§12.

Primitive inventory is sufficient: `string:byte`/`string:byte!`/
`string:word!`/`string:alloc`/`string:substr` for scanning and building
byte segments, `file:read`/`file:write` (RAM-FS aware under C4KE),
`bit:*` ops, first-class environments for symbol tables, and the
c4r.lisp encoder for output. The cell arena started at 65,536 cells,
which c4cc.c's token list alone exhausts, so c4cc-sized inputs needed
`c4sp -c 2000000`. Since 2026-08-26 the arena grows with the live set
and needs no `-c` (§12).

## 3. Language target

Exactly the subset c4cc accepts today, including the 2026-08 additions:
`char`/`int`/pointers, enums, functions, globals with initializers,
global/local arrays (`ATTR_ARRAY` semantics), local initializers,
`switch`/`case`/`default`/`break`, `&array`, `sizeof(array)`, variadic
printf-style calls. Divergences from c4cc are only where c4cc has
outright bugs, and each is listed in §5.1.

Not goals (for now): structs, typedef, preprocessor beyond `#`-line
skipping, floats beyond what c4cc does. (That was the starting target.
Structs, unions, typedef and `do/while` arrived in L7, the
preprocessor in L9, `signed`/`unsigned`/`short`/`long`/`const`/
`volatile` in M4, §14, and `float` and `double`, in software, in F2 of
the floating-point plan: docs/c4-float.md.)

## 4. Pipeline

    source ── lex ──> tokens ── parse ──> AST ── sema ──> typed AST
        ── gen ──> (module ...) instruction lists ── [c4opt:optimize]
        ── c4r:encode ──> bytes ── file:write ──> .c4r  (or RAM-FS)

Modules, each a loadable file in src/c4sp/lisp/:

| file             | provides                  | milestone |
|------------------|---------------------------|-----------|
| c4lc-lex.lisp    | `lex:file`, `lex:string`  | L0        |
| c4lc-parse.lisp  | `parse:program`           | L1        |
| c4lc-gen.lisp    | `gen:module`              | L2–L3     |
| c4lc.lisp        | driver (flags, -O, out)   | L2        |
| c4lc-tokens.lisp | token-dump driver (tests) | L0        |
| c4lc-ast.lisp    | AST-dump driver (tests)   | L1        |
| c4lc-tree.lisp   | tree passes (fold, DFE, inlining) | L6, T3/T4 |
| c4lc-pp.lisp     | preprocessor (`-P -I -D`) | L9        |
| c4lc-ppdump.lisp | preprocessor dump driver  | L9        |
| c4lc-eq.lisp     | compile-and-compare driver (tests) | L5 |

All offsets in bytes unless noted, matching c4r.lisp.

## 5. Token stream (L0)

`(lex:string SRC)` → list of `(KIND VALUE LINE)`, terminated by
`(Eof 0 LINE)`. KIND is an atom; VALUE is 0 except:

- `(Num N LINE)` — integer literals, character literals (value =
  decoded char), hex `0x`, octal `0...`, decimal.
- `(Id "name" LINE)` — identifier, name as a string.
- `(Str "bytes" LINE)` — decoded string-literal bytes. Data-pool
  placement (alignment, the empty-string nul byte, adjacent-literal
  concatenation) is codegen's job, not the lexer's.

Keyword kinds, as L0 had them: `Char Else Enum If Int Return Sizeof
While Switch Case Default Break For Continue Static Extern Attribute
Constructor Destructor`. L7 added `Struct Union Typedef Do`, F2 `Float
Double`, and M4 a second table, `lex:keywords2`: `Const Volatile Signed
Unsigned Short Long`. `void` has a kind of its own, `Void`, since M7b,
so that `(void)` can be told from `(char)`; the parser takes it wherever
it takes `Char`, because void IS char in c4, as in c4's own symbol
seeding. Operator kinds, in c4cc precedence order: `Assign Cond
Lor Lan Or Xor And Eq Ne Lt Gt Le Ge Shl Shr Add Sub Mul Div Mod Inc
Dec Brak`. Punctuation kinds: `Not Tilde Semi Colon Comma Lparen Rparen
Lbrace Rbrace Rbrak Dot` (c4cc returns these as raw chars; c4lc names
them).

Escapes are C's, as c4cc's are: `\n \t \r \a \b \f \v`, octal of one to
three digits, hex; any other escaped character is itself (§14.20). `#` skips to end of line. `//`
and `/* */` comments.

### 5.1 Deliberate divergences from c4cc (all c4cc bugs)

- Newlines inside `/* */` comments increment the line counter (c4cc
  loses count).
- An empty char literal `''` is Num 0 (c4cc leaves stale ival).
- A multi-char literal `'ab'` is the last char, as c4cc.

- A second definition of a function in one unit, static or not, is an
  error, "redefinition of function NAME" (c4fc's says the same). c4cc
  took the later one without a word, and every call in the unit went to
  it, the earlier body's included; `src/tests/multifun.c` is c4cc's test
  of that, and `c4lc_funredef.c` the static pair. A prototype before the
  definition is still fine, and so is a function another unit defines
  again (c4rlink's "duplicate definition", §13.1).

Those four are unconditional. One divergence is **opt-in**, because
turning it on by default would break the differential battery's
premise (the same source, both compilers, byte-identical output):

- `-conforming`: literals have C's types (§14.19), `'ab'` has gcc's value
  (each byte shifted in, the last four kept) instead of its last byte, and
  a backslash-newline in a string is nothing instead of a newline.

  It was added for the escapes: c4cc read `\t` as 8 and `\r` as 10, and
  knew no octal or hex, so `"\033[2J"` was a NUL byte and then `33[2J`,
  and every program that wanted an ANSI escape poked 27 in as an integer
  (src/tests/mandel.c). The escapes are C's without the flag since
  2026-12-17 (§14.20). Older sources still write 9, 13 and 27.

## 6. AST (L1) — implemented

S-expression nodes, tagged by head atom (authoritative comment in
c4lc-parse.lisp):

    (program TOP...)
    (enum (NAME VAL)...)
    (global TYPE "name" SIZE ATTRS INIT)        SIZE nil=scalar, N=array
    (proto TYPE "name" (PTYPE...) VARIADIC ATTRS)
    (func TYPE "name" ((PTYPE "p")...) VARIADIC ATTRS
          (locals (local TYPE "name" SIZE INIT)...) (block STMT...))
    INIT:  nil | (num N) | (str S) | (fnaddr F) | (braces (N...))
    stmts: (block S...) (if E S S|nil) (while E S) (for I C P S)
           (switch E ITEM...) with (case N)/(default) label items
           (break) (continue) (return E|nil) (expr E) (empty)
    exprs: (num N) (str S) (var X) (call F A...) (deref E) (addr E)
           (lognot E) (bitnot E) (neg E) (preinc/predec/postinc/postdec E)
           (cast TYPE E) (sizeof TYPE) (sizeofa X) (comma E...)
           (index E E) (assign L R) (cond C T F) (add..lor L R)

Types are integers exactly as c4cc: CHAR=0, INT=1, PTR levels +2 each;
ATTRS is c4cc's bitmask. (M4 added a band of types at 512, a typed
literal `(num V TYPE)` and optional qualifier-mask fields; §14.) Enum constants substitute as (num N) at use
sites, shadowed by locals/params, as c4cc's symbol table does. The
grammar mirrors c4cc's parse()/stmt()/expr() with two deliberate
differences: `for` is parsed CORRECTLY (c4cc's For branch never
consumes its token, so every `for` dies on "open paren expected" —
dead code no compilable source can reach), and checks that need symbol
classes (lvalues, duplicate cases, sizeof of a non-array identifier)
are deferred to sema/codegen. A function definition's closing brace
terminates its declarator line, and a prototype's ';' is left for the
declarator loop — both exactly as c4cc's parse loop consumes them.

## 7. Codegen (L2–L3)

- **Symbol tables**: assoc lists (globals, then a locals overlay per
  function), entries `(name class type value attrs)` mirroring c4cc's
  Class/Type/Val/Attr so the .c4r symbol section can be emitted
  compatibly.
- **Code**: emitted as the c4r.lisp labelled instruction list —
  `((label N) (ENT 2) (IMM (data 0)) (JSR (code N)) ...)` — with
  `(data OFF)`, `(code LABEL)`, `(extern SYMID)` operand references
  generating the patch table. Labels are allocated from a counter;
  unlike c4cc's asm-c4r there is no second stream to keep in sync.
- **Data segment**: built in a growable byte string
  (`string:alloc` + `string:byte!`); string literals, global scalars,
  arrays, and switch jumptables appended with word alignment where
  c4cc aligns.
- **Data-resident patches**: global initializers holding addresses emit
  `(dcode BYTEOFF LABEL)` / `(ddata BYTEOFF DATAOFF)` — the same
  dpatches c4r.lisp already encodes (types -3/-4).
- **switch**: jumptable in the data segment as dcode patches, same
  shape c4cc emits, but trivially generated from the AST (no
  body-first parse needed).
- **Entry point**: `main` looked up after codegen; `(code N)` entry.

Differential testing is the oracle at every step: compile each
src/tests/*.c with c4cc and with c4lc, run both under c4m, diff stdout.
Byte-identical .c4r output is NOT a goal (c4lc may order data
differently); identical behavior is.

## 8. Optimizer integration (L4)

`c4lc.lisp -O` runs `(c4opt:optimize M)` on the module before
`c4r:encode` — same passes, no round trip through a file. Acceptance:
for each test, `c4lc -O out.c4r` behaves identically to
`c4lc out.c4r` + `c4opt-run.lisp`.

## 9. Bootstrap and C4KE (L5)

- **Self-host circle**: c4lc compiles src/c4sp/c4sp.c → c4sp.c4r; that
  image (under c4m) runs c4lc's own test battery. c4lc is written in
  the language c4sp implements, and compiles the program that runs it —
  the Lisp analogue of c4cc compiling itself.
- **C4KE**: `file:read`/`file:write` already use the kernel RAM-FS
  when present, so compile-edit-run entirely inside C4KE works the day
  codegen does. `c4lc` under C4KE writes its .c4r to RAM-FS and the
  kernel loads it from there (same path test_ramopt.c proved for
  c4opt).

## 10. Roadmap

One commit per milestone; every milestone keeps the full existing
battery green and adds its own target.

- **L0 — lexer.** c4lc-lex.lisp + c4lc-tokens.lisp; golden token dump
  of a sample exercising every kind and quirk; runs native and under
  c4m (`test-c4lc`).
- **L1 — parser.** DONE. Full-subset recursive-descent to AST;
  c4lc-ast.lisp dump driver; golden AST for the sample (native + c4m);
  parses every c4cc-compilable src/tests/*.c (the two files c4cc
  rejects fail at the same constructs), the exact raw-concatenation
  self-compile unit of c4cc (u0.h + load-c4r.c + c4cc.c + asm-c4r.c,
  371 decls, 6.7s native), preprocessed c4sp.c (210 decls), c4.c,
  c4m.c and load-c4r.c.
- **L2 — minimal codegen.** DONE (c4lc-gen.lisp + c4lc.lisp driver).
  Ints/chars/pointers, globals and locals with scalar initializers
  (including "str" and &fn via dpatches), all control flow (`for`
  works), direct + function-pointer calls (JSR/JSRI/JSRS), syscalls
  as opcode+ADJ. A pre-pass gives every function a label, so forward
  calls need none of c4cc's placeholder machinery. Verified four
  ways: src/tests/c4lc_l2.c behaves identically to the c4cc build
  under c4m; src/tests/c4lc_for.c matches committed gcc output; the
  image round-trips through c4r.lisp byte-identically; and c4opt
  optimizes it (514→505 instructions) with identical behavior.
  Deferred to L3: arrays, switch, variadics, sizeof(array).
- **L3 — full subset.** DONE. Arrays (ATTR_ARRAY addressing, global +
  local initializers with zero-fill, char[] packing), sizeof(array),
  &array, &fn in expressions, switch (data-segment jumptable of dcode
  label patches, c4cc's exact dispatch + oob shims), variadics
  (__c4cc_make_va, fake-slot argc), the full __c4_* builtin table.
  Battery: every deterministic raw src/tests program both compilers
  build behaves byte-identically (17 exact + 4 with runtime pointers
  masked + 2 variadic via cpp); switch images roundtrip and survive
  c4opt (the jumptable follows moved code); test_tailcall's million
  mutual calls run flat after the tail pass; and the bootstrap smoke:
  c4lc compiles preprocessed c4sp.c (275KB, 9s native), the resulting
  interpreter runs fac.lisp and c4lc's own parser. Notable c4cc bug
  found: a bare function name as a value emits a bogus LI (loading
  from the code address) — &fn only works there because & rewinds it.
  Excluded from the battery: vararg.c prints return-pc values (layout-
  dependent by nature), oldtest_vararg crashes identically under both
  compilers, genfloat/test_illins are not c4cc inputs.
- **L4 — optimizer in-process.** DONE. `c4lc -O` feeds the fresh
  module straight into `c4opt:optimize` before encoding. The result
  differs from the two-step pipeline only in patch-covered operand
  words (dead values the loader overwrites: in-process resolves them
  fresh, the pipeline preserves stale pre-optimization RAWs), so the
  acceptance bar is identical behavior — checked against the c4cc
  build, the gcc-oracle switch output, roundtrip, and the tail-pass
  million-call test.
- **L5 — bootstrap + C4KE.** DONE, three parts. (1) Battery: c4lc -O
  compiles preprocessed c4sp.c; the resulting interpreter passes the
  sample tests (fac, truthy, call/cc on the CEK machine, switch),
  byte-roundtrips hello.c4r, and runs c4lc's parser. (2) Host
  independence: compiling c4lc_l2.c on three hosts — native c4sp,
  c4sp.c4r under c4m, and the c4lc-built interpreter — produces
  byte-identical images (c4lc-eq.lisp compiles and compares in
  memory; the bare VM cannot write). (3) The compiler inside the OS:
  test_ramcc starts c4sp+c4lc as a C4KE task, the image lands in the
  kernel RAM filesystem, and the kernel executes it from memory — no
  write ever touches the host filesystem.
- **L6 — tree optimizations.** DONE (c4lc-tree.lisp, applied by -O
  before generation). T1: constant folding over expressions and
  control flow — sizeof made literal, ?: / if / while / for with
  constant conditions reduced, && and || collapsed with c4's exact
  result-value semantics; folding whole subtrees before emission beats
  the peephole's fold (c4lc_l2.c: 484 instructions vs 505 the two-pass
  way). T2: dead function elimination — reachability closure from
  main, constructors, destructors, taken addresses and global &fn
  initializers, `__c4cc_make_va` always kept. L6 also forced two
  fidelity additions: a real symbol section (Fun=129 entries carry
  their code label as value — load-c4r's trap-time stacktrace walks
  these, and a symbol-less kernel null-derefs in it), and exit-255
  stubs for prototype-only calls (c4cc compiles those into unresolved
  extern jumps; c4m.c's never-taken float branch needs exactly this).
  See §11 for measurements.
- **L9 — preprocessor.** DONE (c4lc-pp.lisp, `-P` / `-I` / `-D`).
  The last host-toolchain dependency is gone: c4lc preprocesses for
  itself, and all of C4IX -- kernel, library and userland -- now
  builds with no `gcc -E` anywhere.
  It works on TOKENS, not text, which is the only way expansion is
  correct. The lexer gained a pp mode (off by default, so sources
  already through gcc -E lex exactly as before): `#` becomes a Hash
  token, a backslash at end of line splices without advancing the
  line counter, `<header>` comes back as one token, and an identifier
  carries a fourth field saying whether `(` TOUCHED it. That last bit
  is load-bearing -- it is the only thing separating
  `#define ADD(a,b) ...` from `#define TWO (x+y)`, and the standard
  draws the line exactly at that space.
  Supported: `#include` (`"..."` and `<...>`, searched along -I),
  `#define` object- and function-like, `#undef`, `#ifdef`, `#ifndef`,
  `#if`/`#elif`/`#else`/`#endif` with a real constant-expression
  evaluator (defined(), literals, macros, `!` `-` `*` `/` `+` `<`
  `>` `<=` `>=` `==` `!=` `&&` `||`), and gcc's `# 123 "file"`
  markers, skipped so already-preprocessed input still works.
  Stringize (`#param`) and paste (`##`) are supported too, including
  the two-level idiom: an argument is macro-expanded before
  substitution EXCEPT as an operand of `#` or `##`, which is exactly
  why `STR(V)` yields `"V"` while `XSTR(V)` yields V's value. Paste
  splices the two spellings and re-lexes the result, so it can
  produce an identifier, a number or an operator without the
  preprocessor knowing which in advance.
  The spellings are the source's (since 2026-11-27, found by c4cxx's
  byte-identical oracle): under -P the lexer keeps each literal's
  spelling and whether white space came before each token. So `#`
  gives what C and gcc give -- a string or character constant keeps
  its quotes, a number its base and suffix, and there is one space
  where the source had white space and none elsewhere (Duke's
  `assert(stricmp(kind, "*.MAP") == 0)`) -- and `c##ULL` of
  0xfffffffff, a wide number at 32 bits whose value has no spelling,
  re-lexes as 0xfffffffffULL. c4fc's lexer keeps the same two things.
  A wrinkle worth recording: `#if` and `#else` lex as C KEYWORDS, not
  identifiers, so the directive dispatcher maps them back -- without
  that both silently do nothing and every `#endif` looks unbalanced.
  Verified two ways in test-c4lc: src/tests/c4lc_pp.c exercises every
  supported construct against committed gcc-verified output, and --
  the property that actually matters -- preprocessing a real C4IX
  module with c4lc instead of gcc -E produces a BYTE-IDENTICAL
  object. That held for all eleven kernel modules, and the X5 boot
  pins are unchanged with gcc gone from the build.

- **L10 (DONE): `-conforming` escape sequences.** `lex:conforming`
  selects a real C escape table; off by default (§5.1). The decoder
  moved from `lex:escape`, which returned one byte for a fixed
  two-byte escape, to `lex:escape2`, which returns the index just past
  the escape and leaves the byte in the `lex:val` mailbox — the same
  contract `lex:hex` and `lex:octal` already used, which is what makes
  variable-width `\xHH` and `\NNN` expressible. `lex:strend` needed no
  change: a backslash still swallows exactly one byte for
  quote-scanning purposes, and no hex or octal digit is a quote.
  The preprocessor comes along for free, since it works on tokens that
  the lexer has already decoded.

- **L11 (DONE): integer constant expressions in enum bodies.**
  `p:enumbody` took `Num` or `-Num` only; it now calls `p:const`, the
  constant-expression parser that array sizes already used and that
  already resolved enum constants by name. `p:enums` is updated before
  the recursive call, so a constant named earlier in the same body is
  visible to the next one: `enum { A = 1, B = A + 1 }` works.
  `p:const` itself was widened from `+ - * /` to C's full
  integer-constant operator set — `| ^ & << >> + - * / %` and the
  unary `- + ~ !`, with the unary case recursing so `- -1` and `!!X`
  parse. Its other three call sites (case labels, array sizes, brace
  initializers) inherit that, so `int t[1 << SHIFT]` and
  `case FLAG_A|FLAG_B:` now work too. gcc is the oracle for both:
  c4cc's enum parser (c4cc.c:1342) has the same literal-only
  restriction, so this cannot go in the differential battery.

### Beyond L11 (to 2026-09-30)

Three code-generation flags, all off by default, each documented in its
own design doc:

- **`-mcisc`** (c4or1k M12, [c4or1k-design.md](c4or1k-design.md)):
  emits c4mp's `LXI`/`SXI` for a plain `var[idx]` over an 8-byte-element
  array, instead of the generic `IMM/PSH/SHL/ADD/LI`-or-`SI` sequence.
  Only c4mp executes them; c4m traps them. c4or1k's `-cisc` image is the
  user.
- **`-mfuse`** ([fused-opcodes.md](fused-opcodes.md)): runs c4opt's
  `fuse` pass after the peephole pipeline reaches its fixpoint,
  rewriting common two- and three-instruction sequences into the ten
  fused opcodes (79-88). Implies `-O`. c4mp, oisc4, c4bb and libjs run
  the result; c4m has only three of the ten and plain c4 none, so a fused
  image is for those machines. The same pass is reachable for any image
  as `c4sp c4opt-run.lisp -mfuse in.c4r out.c4r`.
- **`-minline`** (2026-09-07, `d445540`,
  [inline-small-functions.md](inline-small-functions.md)): T3
  substitutes an expression body at its call sites, T4 splices a whole
  body in statement position, and T4b lets a body return early through
  optimizer-only `ijmp`/`ilabel` nodes (the C dialect gained no `goto`
  for it; M7b added `goto` later, below).
  Budget 60 AST nodes. A function whose address is taken is never
  spliced or spliced into. Implies `-O`. `-minline-why` reports what the
  pass decided for every function.

Fixes, 2026-09-07 to 09-10 (each with a regression in `test-c4lc` or the
build that found it):

- **`#else` inside skipped text** (2026-09-07, `25498f0`). `#else` and
  `#elif` flipped the top of the conditional stack without asking
  whether an enclosing level was already skipping, so an `#else` nested
  in dropped text started reading it. Both now inherit the enclosing
  skip (`pp:any-skip?`). Found through `raycast-dos32.c4r` in
  `make c4dos-c4ix32`.
- **Codegen errors name their function** (2026-09-10, `b7d3e7a`). AST
  nodes carry no line numbers, so a codegen error now ends
  `(in function NAME)`.
- **A swallowed `#include`** (2026-09-10, `ab6205b`). A directive
  collected every token sharing its line number, but an included file's
  tokens carry their own file's numbers, so a header ending in `#endif`
  could share a number with the includer's next `#include` line and
  swallow it. The header was silently never included. A directive now
  also stops at the next Hash, except `#define`, whose body may hold `#`
  and `##`. Regression: `src/tests/c4lc_ppinc.c`.
- **Inlining** (above) landed on 2026-09-07 with its own correctness
  tests.

### M7b: the C Busybox needs (from 2026-10-20)

The Busybox port (docs/busybox-port.md) measured what c4lc rejects or
gets wrong, with 113 probes in `src/tests/bbport/` checked against gcc.
Every item lands in c4lc and c4fc together, byte for byte, with gcc's
output as the golden: `src/tests/c4lc_pp.c` for the preprocessor and
`src/tests/c4lc_m7.c` for the language.

- **Preprocessor, now c4fc's rules** (`81ca7e7` and the next commit):
  - **`#if defined(X)`** was always false for a defined X. Expansion
    protected a name only when the token just before it was `defined`; in
    `defined(X)` that token is `(`.
  - **`#if 1 / #elif 1 / #else`** ran the `#else` arm too. A level is now
    false, true or `'Done`.
  - **`#include "x.h"`** is found beside the including file, then along
    `-I`. `<x.h>` searches `-I` only, and the working directory is the
    last resort.
  - **Blue paint:** a macro is not expanded inside its own expansion, so
    hush's `#define msg_and_die_if_script(lineno, ...)
    msg_and_die_if_script(__VA_ARGS__)` terminates.
  - **A function-like name with no `(`** stands for itself instead of
    being an error.
- **Variadic macros:** `...` with `__VA_ARGS__`, GNU `name...`, and GNU
  `, ## __VA_ARGS__`, which drops the comma when the variable part is
  empty. Busybox's generated `autoconf.h` defines every
  `IF_FEATURE_X(...)` this way.
- **`(void)` parameter lists and unnamed parameters.** `void` has a token
  kind of its own (`Void`) for this one purpose. The parser takes it
  wherever it takes `char`, which is what `void` is in c4.
- **`sizeof` of any expression** (`2781e7a`):
  - `sizeof x`, `sizeof(*p)`, `sizeof(G.buf)` and `sizeof("lit")`;
  - `sizeof(T[n])` is `sizeof(T) * n`.
  - The parser keeps `(sizeofa NAME)` for a name and makes
    `(sizeofe E)` for anything else.
  - The generator works the size out from the operand's type and never
    evaluates it (`g:sizeofx`). A string is its bytes and the NUL, and an
    array member is its storage.
  - In constant expressions, `p:const` gains `sizeof(type)`,
    `sizeof("lit")`, the comparisons, `&&`, `||` and `?:`. A struct's
    size came with M9, when the parser began to lay structs out
    (`p:slayout`, 14.8).
- **Function pointers** (`c8b1bf0`):
  - `T (*name[N])(params)` declares an `int` (or an array of them), since
    c4 calls through any word -- or a word whose type says what comes
    back, when that is neither an `int` nor a `char` (14.25). The
    parameter list is skipped, unless it has a float or a double (14.13).
  - A call through any expression, `(calle TARGET ARGS…)`, compiles to
    what a JSR would leave behind: the arguments, `IMM` of a return
    label, `PSH`, the target in A, then `JMPA`. The return label is a
    code patch, so the optimizers keep it.
- **`goto` and labels**:
  - `goto NAME;` and `NAME:` are recognised by their shape; `goto` is no
    keyword.
  - The labels are per function (`g:ulab`). A goto to a label that is
    never placed is an error.
  - In a function that has one, T1 drops no constant-condition branch,
    since a goto may enter it. T3 and T4 never splice such a body.
  - `g:scanstmt` counts the frame words declared inside a labelled
    statement.
- **`enum` anywhere a type goes** (`e0d26d3`): `p:spec` reads
  `enum [TAG] [{…}]` as an `int` (`p:enumspec`).
- **Static locals** (`2a0dc89`):
  - A static local is a global named `FUNCTION.NAME`, which `p:statics`
    declares. `p:hoist` puts it just before the function, and
    `p:srenames` maps the plain name inside it.
  - T2 drops it with a dead function.
- **Aggregate initializers**:
  - The parser builds `(agg ITEMS)`, whose items are `(num)`, `(str)`,
    `(name F)`, `(fnaddr F)`, nested `(agg)`, `(desig I X)` and
    `(mdesig M X)`. A list of plain numbers stays `(braces (N…))`.
  - `g:globalaggr` walks it against the type twice: first placing the
    strings pointers take, then writing values at their offsets in the
    zeroed storage. String pointers and function addresses become data
    patches.
  - Brace elision, `[i] =` and `.m =` work, and a union takes one value.
  - T2's roots include every function named anywhere in an initializer.
  - `extern T x[];` declares without sizing.
- **Another unit's function in data**: in an object, a data word holding
  an extern function's address is `(dsym SLOT K)`, written as patch type
  -5 (address a data offset, value the symbol id). c4rlink resolves it
  to -3 or -4.
- **`inline`, `restrict`, `__extension__` and `__attribute__`**:
  `p:untag` drops them from the tokens before parsing. It keeps an
  `__attribute__` that names constructor or destructor.
- **Struct assignment**: `g:structassign` does both addresses, the size
  and `MCPY`, what a builtin `memcpy` call compiles to. The right side
  must be an lvalue.
- **A global's address in an initializer**: `&x`, or an array's name,
  wherever a function's address may go.
  - The patch is `(dglo SLOT NAME)` until the end of the unit, when
    `g:resolvedglo` makes it `(ddata SLOT OFF)` with the bss placed, or
    `(dsym SLOT K)` for extern data, which `g:extdata` registers last.
  - c4fc's `GLOBAL-PAT` does the same at once: `STRPAT,` for an
    initialised global, `SYMPAT,` for extern data, and `GLOPAT,` (flag 4,
    the value a global's number, mapped through `GOFF`) for the rest.
  - `int x;` before `int x = 9;` is one object, at the definition, as in
    c4fc: `g:laterinit?` skips the first.
- **A local array's or struct's brace list**:
  - `p:linit` parses it as a global's, but a leaf that is no constant is
    `(expr E)`. A leaf is an expression when it starts with `&`, or has a
    string, a type name, or a name that no enum or static const answers
    before the next `,` or `}`.
  - An array's list of plain numbers keeps its element-by-element stores.
    Anything else is `g:localaggr`'s: the global walk in a third mode,
    `'local`, records each value and its offset; then, as the declaration
    runs, an `MSET` of the whole local and each record stored.
  - c4fc walks it at parse time into `(offset type node value)` records,
    which its `n_lagg` node stores in the same order.
  - Both forms take their constants from a template in the data, with one
    `MCPY`, once the stores would weigh enough (14.14).
  - T2 sees the calls in it (`t:aggrefs`, c4fc's `REFS n_lagg`); T1 folds
    none of it.
- **`__func__`, `__LINE__` and `__FILE__`**:
  - `__func__` (and GNU's `__FUNCTION__` and `__PRETTY_FUNCTION__`) is a
    string of the function's name, made by the parser.
  - `__LINE__` and `__FILE__` are made by the preprocessor (`pp:builtin`)
    when a name would be emitted as itself, so a `#define` of either
    still wins. The file is the name it was opened by: a `PPDir` marker
    now carries it next to the directory.
  - A line number counts logical lines: a backslash-newline does not
    advance it, in either compiler, so after one it is short of gcc's.

## 11. Measured results (2026-08-03)

The three big images, compiled three ways. "c4opt" is the peephole
pipeline over the c4cc image; "c4lc -O" is tree passes + generation +
peephole in one process. Counts by c4r-roundtrip's decoder.

| image | c4cc          | c4opt(c4cc)   | c4lc -O       | c4lc vs c4cc |
|-------|---------------|---------------|---------------|--------------|
| c4ke  | 23,260 / 339K | 20,710 / 312K | 18,495 / 276K | −20.5%       |
| c4sp  | 19,695 / 280K | 18,719 / 270K | 16,125 / 235K | −18.1%       |
| c4m   | 15,215 / 225K | 14,538 / 218K | 11,139 / 172K | −26.8%       |

Runtime, all through native c4m:

- **Kernel boot** (`c4ke.c4r test_basic`, cycles to "Kernel ready",
  exactly reproducible run to run): c4cc 898.0k, c4opt 890.5k, c4lc
  **801.9k (−10.7%)**. Wall-clock boot time is unchanged — C4KE's
  boot is dominated by fixed measurement windows, so the win shows in
  cycles, i.e. in work done, not in waiting.
- **Compiler workload** (c4sp.c4r hosting c4lc-eq.lisp compiling
  c4lc_l2.c, median of 3): c4cc build 10.5s, c4opt build 7.32s, c4lc
  build **7.31s — 1.44x faster** than the c4cc build. Output stays
  byte-identical on every variant.
- **innerbench** (`make test`): scores carry ±5-10% run-to-run noise
  from scheduling and interval sampling; medians move the right way
  (total runtime 9.55s c4cc-everything → 8.6-9.4s optimized configs)
  but individual runs overlap. The deterministic metrics above are
  the honest comparison.
- All three c4lc images are drop-in: the c4lc kernel passes
  test-c4ke-ramfs (including compiling inside itself), the c4lc c4sp
  passes the sample battery, and the c4lc c4m runs innerbench's
  nested source-interpreted C4KE.

## 12. Risks and mitigations

- **Speed.** 70x interpretation penalty under c4m (§2). Mitigations:
  native c4sp for development; `c4opt`-optimize c4sp.c4r itself (the
  optimizer improving its own host); if needed, pack the token stream
  into a byte string instead of cons cells.
- **GC pressure.** Token list + AST for c4cc.c ≈ a few hundred
  thousand cells. As first written this needed a large `-c`; since
  2026-08-26 the arena grows with the live set, so no `-c` is needed
  (c4sp-design.md §4.10). The GC is conservative mark&sweep and
  already survives gcloop; watch `gc:stats` in stress tests.
- **Dialect traps** (hard-won this session):
  - Falsiness is `false`, `nil`/`()` and integer `0` (Lisp-style, since
    2026-08-03 — see c4sp-design §2). `0.0` and `""` are truthy. Note
    that a `Num 0` token VALUE is falsy: branch on token kind, never on
    a value that can legitimately be 0.
  - `next` is the only tail call; use it for self-loops. Non-tail
    helper calls are fine (CEK absorbs depth).
  - `=` compares strings by content, atoms by id — both cheap.
  - `argv` elements are ATOMS, not strings: `length` is 0 and
    `string:byte` errors on them. Stringify with `(+ "" a)` before
    string operations; `file:path`/`file:read` accept atoms directly.
  - Paren discipline: check edits with a paren-stack script before
    running; the reader's errors are terse.
- **c4cc quirk drift.** Divergences are pinned in §5.1 and asserted by
  the golden lexer test; anything else that differs is a c4lc bug
  until proven otherwise by the differential battery.

## 13. How images are built: units and c4rlink

The standard way to build a multi-file image in this tree (C4IX,
c4or1k, c4sc, c4mp) is **separate compilation, then link**:

1. Each module is compiled on its own to an object:
   `c4sc-host compile -O -c -I <dir> <dir>/mod.c mod.c4o` (the Makefile's
   `$(call lc64)`; `./c4sp -R c4lc.lisp` takes the same arguments, and
   `make C4LC=interp` uses it). `-c` makes
   undefined prototypes extern symbols with SYMBOL-typed patches and
   makes `main` optional. `-P`/`-I`/`-D` use c4lc's own preprocessor,
   so no `gcc -E` is involved. The Makefile's `c4lc_compile_par` macro
   runs the units in parallel.
2. `c4rlink a.c4o b.c4o ... -o image.c4r` resolves the externs and
   writes a `.c4r` (format version 3). `-s` strips the symbol table for
   a release image; `-r` (library mode) allows unresolved symbols, which is
   how a `.c4l` library such as `libc4ix.c4l` is made.
   By default it also drops the functions nothing reaches (`--no-gc`
   keeps them) and keeps one copy of c4lc's helpers (`--no-fold`,
   docs/link-fold.md). Inputs between `--start-lib` and `--end-lib` are
   linked only if they define something still undefined. A global
   several units define is one object (13.1). src/c4cc/README.md has
   every flag.
3. For 32-bit targets (c4bb, `c4m32`), use `c4sc-host32` (`$(call
   lc32)`) and `c4rlink32`. `c4sp32` running c4lc.lisp writes the same
   bytes (`make test-c4sc32`); `C4LC32=interp` picks it.

Do not build these with c4cc: it has no structs, typedef or
preprocessor, and its images are 18–27% larger (§11). Single-file
images (`c4sp.c4r`, C4DOS) are compiled by c4lc in one step without
`-c`.

### 13.1 Globals defined more than once (2026-11-13)

C lets a unit define a global at file scope with no initializer, `int x;`,
and lets several units do it: a *tentative definition*. Headers do it --
Duke Nukem 3D's `control.h` defined `KeyMapping` in every unit that included
it -- and gcc (`-fcommon`) and ld make them all one object. Until 2026-11-13
c4lc and c4rlink kept one copy per unit: c4rlink printed "duplicate
definition of 'x' ..., keeping first", merged the symbol and left every unit
using its own storage, so Duke's Keys Setup read a `KeyMapping` that no one
had written. The rule now:

- **Across units (c4rlink, `common_plan`).** A global defined in several
  inputs is one object. A tentative definition gives way to the one that has
  an initializer; when none has one, the biggest is kept (the first of
  equals). Every reference the other units make to theirs -- code, data
  words, the symbol -- moves to the one kept; their own storage stays,
  unused. Two definitions that both have initializers stop the link:
  `c4rlink: multiple definition of 'x': in 'a.c4o' and in 'b.c4o'`. A
  tentative definition bigger than the initialized one it gives way to is
  warned about. `--warn-common` names every global it merged. Functions are
  as they were: a second definition is ignored, with the old warning.
- **Statics are private.** A static's name is never found by another
  module. Before, a global or an `extern` in a later module met the static
  of the same name (advent's `static read` before libc's `read`, ROTT's
  `static floor` before libc's `floor()`, Quake's `static forward, right,
  up`), warned "duplicate definition", and an `extern` bound to the static.
- **In one unit (c4lc and c4fc).** `int x; int x;`, `int x = 1; int x;` and
  `int x; int x = 1;` are each one object, the initialized one if there is
  one (c4fc's DECL already did this; c4lc made two objects of the first two).
  `int x = 1; int x = 2;` is an error, "redefinition of x"; a static's two
  stay two objects in both compilers, as before. A function given two
  bodies is an error too, static or not: "redefinition of function f"
  (2026-12-07, §5.1).
- **A global set at start-up is initialized (2026-11-15).** `int *p =
  &t[4];`, which `__c4lc_init` sets before `main` (14.8), is a definition
  with an initializer: c4lc and c4fc give it a zero word in the
  initialized data, as `int *p = 0;`, and no `ATTR_COMMON`. So a second
  in the unit is "redefinition of p", another unit's `int *p = &u[1];`
  stops the link with "multiple definition of 'p'", as ld stops gcc's, and
  an `int *p;` elsewhere gives way to it. Until then the global was
  tentative, and two units that each set it were merged without a word,
  with both constructors writing the one object.
- **How c4rlink knows.** In an object (`-c`), c4lc and c4fc mark the symbol
  of a non-static global with no initializer `ATTR_COMMON` (0x80; c4lc-gen's
  `g:tattrs`, c4fc's `COMMON?`), and follow its storage with a word that
  nothing uses. An object does not record its globals' sizes: c4rlink takes
  a global as running to the module's next global (static or not) or to the
  end of its region, which every byte of c4lc's and c4fc's BSS belongs to.
  The spare word puts the address just past a tentative global -- `&a[N]`,
  which the compilers fold to one constant -- inside that span, so it moves
  with the global and never names the next one. An older object (no mark) is
  read by its BSS at 32 bits (`C4R_HDR_BSS`: a global there has no
  initializer); c4cc's objects have neither, and nothing of theirs is
  tentative.
- **Not covered**: a program's global of the same name as one in a shared
  library it is linked against with `-l` stays the program's own; the
  library keeps its own, as before.

`src/c4sp/tests/common-link.sh` (in `test-c4lc`) links `src/tests/common_a.c`,
`common_b.c` and `common_c.c` at 32 and 64 bits, plain and `-O`, in three
orders and with a `-r` library; before this they printed `common 11 0 0 5 7
5011`, now what gcc does, `common 111 4 42 5 7 7111`. `test-c4fc` holds c4fc's
objects of these units and the one-unit cases to c4lc's, byte for byte.
`common_a.c`'s `int *tend = &table[4];` joined them on 2026-11-14, when
c4fc gained initializers set at start-up (c4fc-design.md). With `common_f.c`'s
tentative `tend` the link prints the same line; with `common_e.c`'s, set at
start-up too, it stops ("multiple definition of 'tend'"), and
`c4lc_dynredef.c`, which sets `r` at start-up twice, does not compile.

The ports had, besides Duke's 177 (which `games/duke3d` had since defined once
each): BSD hack's `PC`, `BC`, `UP` (also in `c4bsd.c`, unused there), sail's
`gid_t` twice in one unit (`gid_t gid;` with no `gid_t` typedef in C4IX's
headers, which c4lc takes as two `int` globals, `gid_t` and `gid`) and
backgammon's `args` twice in one unit, none of them read from two copies; and
the static clashes above, of which no `extern` reached a static. A survey of
every multi-object link in the C4IX and bare-machine images found 372
"duplicate definition" warnings in 166 links before, and none after
(2026-11-13). With every object rebuilt by the new compilers, `--warn-common`
names three merges in those links, hack's `PC`, `BC` and `UP`, and none
stops a link.

## 14. Integer types and qualifiers (M4, 2026-10)

`signed`, `unsigned`, `short`, `long`, `const` and `volatile` are real,
in c4lc and in c4fc, and the two still emit the same bytes (c4fc's side
is in [c4fc-design.md](c4fc-design.md), "Integer types").


### 13.2 Weak symbols (2026-12-29, plan-c4cxx X6)

`__attribute__((weak))`, between a declarator's stars and its name, after
a prototype's parameters, or ahead of the type at file scope (before or
after `static`/`extern`: opendoas's `__attribute__((weak)) void
__explicit_bzero_hook(...)`), as `constructor` goes, sets the symbol's
`ATTR_WEAK` (0x100). The gcc port's assembler (c4as) is to set the same bit
for `.weak` and for every global symbol of a `.comdat` group, and c4cxx for
its link-once code (inline functions, template instances, key-less
vtables), which is the same rule.

- **A weak definition gives way (c4rlink, `weak_plan`).** Of a name's
  definitions, the first that is not weak is kept, or else the first weak
  one. Every reference of the units whose copy gave way moves to it: calls
  and other code addresses (`code_ref`, an exact entry), code addresses in
  data (vtables), and a global's data references (as a tentative
  definition's, `ref_at`). Their own copies stay, unreached, and gc drops
  the functions. No warning; two that are not weak are as 13.1 has them.
- **A weak extern nothing defines is 0** in a program, in code and in data,
  and its patch goes, so that no loader moves it. A `-r` library leaves it
  for the link that uses the library. It links no `--start-lib` member (as
  ld does no archive's: libgcc's thread checks of pthread's functions),
  though a member linked for another reason resolves it.
- **c4lc does not make a weak function's body part of another:** `-O`
  neither inlines it (T3, T4: `t:noinline?`) nor tail-calls it (c4opt's
  `JSR f; LEV` -> `JMP f+2` takes the callee's ENT from this unit's copy,
  and c4rlink moves only calls to the entry).
- **A definition in the static link beats a shared library's**, weak or
  not: a name some input defines is resolved there, and only what no input
  defines is left to the `-l` library (and so to the loader), as ELF has
  it. A weak extern a `-l` library defines stays a reference for the
  loader; only one nothing defines is 0.
- c4fc drops the attribute with the others it has no use for (not yet
  refused). `test-c4lc-weak`: three units, three link orders, 32 and 64
  bits, plain and `-O`.

### 13.3 Constructor and destructor priorities (2026-12-29, plan-c4cxx X6)

`__attribute__((constructor (N)))` and `destructor (N)` (and on a
prototype, after its parameters) give the function's entry in the
constructor or destructor list priority N; one without is 65535. A program
runs constructors lowest priority first and destructors highest first, as
gcc's `.init_array.N` and `.fini_array.N` do; those of one priority in link
order, as before. The lists in a `.c4r` stay one word an entry, so no loader
changed: the priorities are in the object, and c4rlink orders the lists.

- **The object's `prio` chunk** (in the extension trailer after S, docs/
  c4-explorer.md 2.1; its last letter lower case, so a tool that changes
  the code keeps it): the tag `prio` (the bytes p r i o, low first), a
  length word, then one word for each constructor list entry, in the
  list's order, then one for each destructor list entry: each its priority.
  The length is (constructors + destructors) x the word's bytes. An object
  whose entries are all 65535 has no chunk, so it is the bytes it was. c4lc
  writes it (c4lc-gen's `g:priochunk`) before SVAR and SMAP; the gcc port's
  c4as writes it from `.c4ctor SYM,PRIO` and `.c4dtor SYM,PRIO`.
- **c4rlink** reads it (load-c4r.c keeps it for c4rlink only, with
  `LOADC4R_SVAR`), gives each merged entry its priority, and sorts the
  lists (`order_cnde`, a stable insertion sort: nothing moves when all are
  65535). A `-r` library writes the chunk for its merged lists when any
  entry has a priority, for the link that uses it.
- In a static link libc's own constructors are entries like the program's,
  at 65535, after the program's in link order: a constructor of the
  program's with a priority runs before them, and one that prints there
  finds stdio not set up. gcc keeps 0-100 for the implementation; giving
  libc's constructors and destructors such a priority is left for the gcc
  port's libstdc++ step.
- `test-c4lc-prio`: three units against gcc's build of the same files
  (constructors note their order, `main` prints it, destructors print),
  three link orders, 32 and 64 bits, plain and `-O`, and through a `-r`
  library.
### 14.1 The types

| type | code (+2 per `*`) | `sizeof` | value range |
|---|---|---|---|
| `char`, `void` | 0 | 1 | signed 8-bit (`LC` sign-extends; `CHAR_MIN` is -128) |
| `int`, `signed`, and `long` on a 32-bit target | 1 | word | the word, signed |
| `unsigned char` | 512 | 1 | 0..255 |
| `signed char` | 576 | 1 | -128..127, same representation as `char` |
| `short` | 640 | 2 | -32768..32767 |
| `unsigned short` | 704 | 2 | 0..65535 |
| `unsigned`, `unsigned int` | 768 | word | 0..2^32-1 **at both word sizes** |
| `unsigned long` (and `unsigned long long` on a 64-bit target) | 832 | word | the word, unsigned |
| `__c4_int32` (`int32_t`) on a 64-bit target (14.19) | 1024960 | word | -2^31..2^31-1, kept sign-extended; `int` on a 32-bit target |
| `long` and `long long` on a 64-bit target (14.23) | 896 | word | the word, signed: an `int`'s code, but a `long` against an `unsigned` |
| `long long` on a 32-bit target (M8, 14.7) | 896 | 8 | signed 64-bit, in two words |
| `unsigned long long` on a 32-bit target | 960 | 8 | 0..2^64-1 |
| what `sizeof` is on a 64-bit target (14.25) | 960 | word | the word, signed, but an `unsigned long` against an `unsigned` |
| `struct` k | 1024 + 64k | layout | — |

The band at 512 uses the struct rule — 64 apart, two per pointer level
— so `g:plevel` is one formula for everything at or above 512, and the
codes in a `.c4r` symbol record for the old types did not change.
`long` is word-sized. `long long` is 64 bits at both sizes: the word on
a 64-bit target, and two words on a 32-bit one (14.7). Any
order of specifiers parses (`unsigned const short`, `long unsigned`),
and a typedef name only counts as a type while no other type word has
been seen, so `unsigned T;` declares a `T`.

Storage did not change shape for scalars: a global or a local still
takes a whole word. ARRAYS of the new narrow types pack, one byte for
`unsigned char` and `signed char` as for `char`, two for the shorts
(`g:estride`), so `sizeof(short) == 2` and `sizeof(short[5]) == 10`.
Struct members took whole words too until M9; since then a struct is
laid out by C's rule, as gcc lays it out (14.8).

`unsigned int` is 32 bits on a 64-bit host too, because that is what
code written for it (CRC32, inflate, hashes) assumes. Its values are
kept in [0, 2^32) there: every load of one masks (`LI; PSH; IMM
0xFFFFFFFF; AND`), and so does every cast, assignment, `++` and result
that could leave the range. In that range the signed opcodes already
give the unsigned answer, so a 64-bit host compares and divides a uint
with the ordinary `LT`/`DIV`.
A uint converts to itself, so `++x` and `--x` cut their value after
the store when it is wanted, as an unsigned char's is cut to 8 bits
(before 2026-12-11 the word kept the carry: `++x` of 0xFFFFFFFF stored
what loads as 0 but was 2^32, and libtomcrypt's ChaCha counter never
carried; `c4lc_u32.c`). `x++` and `x--` give the loaded value, already
in range, and the compound assignments are their binary operators'.

### 14.2 What the generator emits

`g:typeof` answers what an expression's type will be WITHOUT generating
it. A binary operator needs that for its right operand before it emits
its left one: once the left side is pushed, nothing in the VM can reach
it to convert it. It mirrors `g:expr`'s typing exactly, c4's own quirks
included (`char + 1` is a `char`; `?:` has its else-arm's type).

- **Usual arithmetic conversions.** Everything narrower than a word
  promotes to `int`; then `int < unsigned < unsigned long`. When neither
  operand is unsigned the code is what it always was. Because c4's
  `int` is a word and `unsigned` is 32 bits, the 32-bit C rule is
  applied at both sizes: `-1 < 1u` is false, `u == -1` is true — what
  gcc says for `int`. `long` against `unsigned` is a `long` at 64 bits, as
  LP64 gcc says (14.23; until 2026-12-17 it was unsigned, c4's `long`
  having been its `int`).
- **Ordering** of a whole unsigned word (`unsigned long`, and
  `unsigned` on a 32-bit host): both operands `XOR` the sign bit, then
  the signed compare. `==` and `!=` need nothing.
- **Division** of a whole unsigned word: a call to the `udiv`/`umod`
  helper.
- **`>>`** of a whole unsigned word: by a constant `k`, `SHR` then `AND
  ~(-1 << (W-k))` (nothing for k = 0); by a variable, `LSR`.
  `<<` is the same opcode either way.
- **Loads**: `unsigned char` is `LCU` (it was `LC; PSH; IMM 255; AND`); `short` and
  `unsigned short` are `LH`/`LHU`; a 64-bit host's `unsigned`
  masks. **Stores**: the one-byte types `SC`, the shorts `SH`,
  everything else `SI`.
- **Casts emit conversion code**: truncation to a narrow type (`AND`
  for the unsigned ones, a shift up and an arithmetic shift down for
  the signed), and the 32-bit mask for `unsigned` on a 64-bit host.
  A source type that already fits emits nothing. This includes
  `(char)`, which until M4 emitted nothing: it is the one change M4
  makes to an image built from existing source, and it is a fix
  (`(char)300` is 44). Measured over the corpus: the 272 images of
  `src/tests/*.c` (plain, `-O`, `-minline`), C4KE, C4DOS and the twelve
  C4IX objects are byte-identical to the pre-M4 compiler; the 17 that
  differ all differ only because `include/stdio.h` casts with `(char)`,
  and are identical again with that one conversion switched off.
- **Assignment, `++`/`--`, `return`** convert to the target type for
  the new narrow types and for `unsigned` on a 64-bit host, so the value
  of `(s = 70000)` for a `short s` is 4464. `char` keeps c4's own rule —
  `c = 300` stores 44 and has the value 300 — because changing it would
  change every program there is. A post-increment stores the new value
  unconverted and takes the step back off it, which is exact because
  every load converts.
- **`?:`** with an unsigned arm converts both arms to the usual
  arithmetic type (otherwise it keeps c4's else-arm type). One
  deviation: under `-O` a `?:` whose CONDITION is a constant folds to
  the arm it keeps, which then has its own type — `1 ? -1 : 0u` is the
  int -1 there and `4294967295u` without `-O`. The tree pass has names,
  not types, so it cannot see the other arm's; c4fc folds the same way.

The two helpers (`udiv umod`, `g:helpbody`) are emitted once each,
after the last function and the prototype stubs, in that fixed order,
and only if something called them. A call is `PSH; JSR label; ADJ n` to
a label in the same unit: there is no symbol, nothing to link and
nothing for the loader to know, so `-c` objects work unchanged. There
were six until 2026-11-13: the 16-bit loads and store and the logical
shift by a variable (`ld16s ld16u st16 lsr`) were helpers too, because
computing two byte addresses from one address needs it twice and this
machine has no way to copy the top of the stack. They are opcodes now,
`LH LHU SH LSR` (docs/c4-16bit.md), and c4fc emits the same.

### 14.3 Literals and constant folding

`u`/`U` and `l`/`L` suffixes lex (`NumU`, `NumUL` tokens). `123u` is
`unsigned`, or `unsigned long` if it does not fit 32 bits; any `l` with
a `u` makes it `unsigned long`; `l` alone changes nothing. The AST node
is `(num V TYPE)` — the third field only for an unsigned literal. A hex
literal WITHOUT a suffix stays a signed `int` however large (C would
make `0xFFFFFFFF` unsigned on a 32-bit `int`): doing that would change
the meaning of existing c4 code, so write the `u`. Under `-conforming`
a literal has C's type instead, with int counted as 32 bits (14.19).

`p:tfold` (c4lc-parse.lisp) is c4's arithmetic on typed constants, used
by the parser's constant expressions (array sizes, case labels, enum
values, initializers) AND by the tree pass, so a constant folds to the
same number wherever it is folded. Its signed branch is exactly what
both always did. The `>>` it folds is arithmetic for `int` and logical
for unsigned — which also fixed c4fc's constant expressions, whose `>>`
was Forth's logical `RSHIFT`.

### 14.4 Qualifiers

A qualifier mask rides BESIDE the type, never in it: two bits per
pointer level, bit 2k `const` and bit 2k+1 `volatile`, level 0 the
object itself. `const char *p` is const at level 1, `char * const p` at
level 0, an array's elements one level up from the array. The AST
carries it as an optional trailing field, written only when it is not
zero, so a program without qualifiers parses to exactly the tree it
always did (`c4lc-ast.txt` is unchanged):

    (global TYPE "x" SIZE ATTRS INIT Q)   (local TYPE "x" SIZE INIT Q)
    ((PTYPE "p" Q) ...)   (cast TYPE E Q)   member (TYPE "m" ASIZE Q)
    (func ... BODY RQ)    (proto ... ATTRS RQ PQS)   (typedefd "T" TYPE Q)

The symbol table carries it too (`g:symq`), and `g:qualof` computes an
expression's mask the way `g:typeof` computes its type: `*` and `[]`
shift down a level, `&` up, a member inherits its struct's level-0 bits
(an array member hands them to its elements), a cast says its own.

**const.** Errors, which stop the compile:

    error: assignment of read-only location (in function f)
    error: increment of read-only location (in function f)
    error: decrement of read-only location (in function f)

for a write to a const object, through a pointer to const, to a member
of a const struct, or to an element of a const array. Warnings, when a
const below level 0 is dropped without a cast:

    warning: assignment discards const qualifier (in function f)
    warning: initialization discards const qualifier (in function f)
    warning: passing argument N of g discards const qualifier (in function f)
    warning: return discards const qualifier (in function f)

c4fc words them identically (test-c4fc holds it to the same golden
files). Storage is unchanged — the VM has no read-only pages. A
`static const` scalar with a constant initializer is a constant from
there on wherever C wants one (`int t[N]`, `case N:`), converted to its
type, and keeps its storage.

**volatile.** Every read and write of a volatile object must be one
access, in order. The generator emits one load or store per access the
source asks for and caches nothing, so the audit is of what could merge
or drop one later:

- the tree folds combine LITERALS only and never drop an operand that
  is not one — nothing to do;
- the peephole passes fold `IMM`/`IMM` windows and delete only code
  after `JMP`/`LEV` up to the next label — unreachable code — and the
  fused forms (`LDL`, `LDG`, …) are still one access each;
- `-minline` was the one real risk. T3 substitutes an argument's TEXT,
  so a parameter read twice reads the argument twice and an unused one
  drops it. The tree has names, not types, so it is told by name:
  every variable declared with a volatile anywhere in its type, or of a
  struct type with a volatile member, is an access with a side effect
  (`t:vnames`). T3 then refuses such an argument (`t:pure?`), and T4
  binds it to a local, evaluated once (`t:dupok?`).

`src/tests/c4lc_m4v.c` pins it in `c4rdump`'s patch listing: eight
references to a volatile global plain, `-O` and `-minline`, against a
non-volatile control that `-minline` takes from five to six. A 16-bit
volatile access is one `LH`, `LHU` or `SH` since 2026-11-13
(docs/c4-16bit.md); before, it was two byte accesses.

A spliced call also keeps the conversions the call made: an argument
for an `unsigned char`/`signed char`/`short`/`unsigned short`/`unsigned`
parameter, and a value returned as one, is wrapped in a cast (`t:cwrap`).

### 14.5 The preprocessor

The six new words lex as identifiers in `-P` mode and become keywords
after expansion (`pp:kwfix`) — C's own phase order — because a header
can `#define` them: `include/stddef.h` says `#define unsigned` (to
nothing) and `#define long int` under `__c4cc__`, for c4cc. Since
0f47b17 every keyword does the same: in `-P` mode every word lexes as
an identifier, and `pp:kwfix` turns the survivors back into keywords
from both tables (`lex:keywords`, `lex:keywords2`), as c4fc's lexer
already did. So `#define int long long` (src/tests/factorial.c),
`#undef`/`#ifdef` of a keyword and `#x` of one (its spelling, not 0)
work; `src/tests/c4lc_pp.c` pins them against gcc.

Those two defines are guarded by `#ifndef __c4_inttypes__`, and c4lc's
preprocessor predefines `__c4_inttypes__=1` before any `-D`
(`pp:builtins`, run when c4lc-pp.lisp loads); c4fc's `PP-RESET` does
the same. So stdio.h, stdlib.h and stdarg.h, which pull in stddef.h, no
longer take `unsigned` away — and `unsigned long` is `ulong`, not `int`.
A `gcc -E` whose output goes to c4lc or c4fc stands in for that
preprocessor and passes it too: `$(PREPROC_LC)` in the Makefile is
`$(PREPROC) -D__c4_inttypes__=1`, used by every rule that pipes gcc -E
into c4lc or c4fc (the c4lc -P / gcc -E object identity on vfs.c and
test-c4fc's preprocessor and codegen sweeps among them). `$(PREPROC)`
alone still feeds c4cc, and the c4cc-vs-c4lc runtime differentials,
which compile the same text with both. c4dos's `cpp` does not define
it (nor does build-images.sh's `$PREPROC`, which feeds c4cc32; its
`$PREPROC_LC` feeds c4lc). Every image c4lc builds was checked
byte-identical across the change: the sources it reaches use `long`,
which was `int` before and is `int` now. c4sc.c4r is the exception by
design — it is c4lc's preprocessor compiled, so it gains the builtin
too.

`-D NAME=VALUE` no longer leaves the lexer's `Eof` inside the macro,
which made `#if N == 1` misread.

`#if` arithmetic is `intmax_t` and `uintmax_t`, 64 bits at either word
size, as C asks (docs/busybox-port.md section 9, O2): four 16-bit limbs,
unsigned where an operand is, every operator of C's. It was one word,
signed, before. A test such as `UINTPTR_MAX >= UINT64_MAX` now tells 32
bits from 64; OpenTyrian's `swar.h` makes exactly that test, and its
port settled it by hand before (games/tyrian/README.md).

c4lc runs its preprocessor with `-P`, or with `-I` or `-D`, which imply
it. Otherwise the source is taken as already preprocessed, as `gcc -E`
output is.

### 14.6 Tests (test-c4lc, test-c4fc, test-c4sc-back, test-libjs)

- `src/tests/c4lc_m4.c` — the battery: wraparound, compares across the
  sign bit, division of top-bit values, logical shifts, packed 16-bit
  arrays, struct members, casts, the usual arithmetic conversions,
  CRC32 and FNV-1a. Its goldens are gcc's: `c4lc-m4-64.txt` (`gcc`)
  for the 64-bit image and `c4lc-m4-32.txt` (`gcc -m32`) for the one
  `c4sp32` builds and `c4m32` and libjs run; plain, `-O`, `-minline`.
- `src/tests/c4lc_m4q.c` (warnings, then it runs) and
  `src/tests/c4lc_m4e.c` (nine refused writes, `-P -D CASE=n`).
- `src/tests/c4lc_m4v.c` — volatile, above.
- All three are in `C4FC_GEN_SWEEP` and `C4SC_BACK_DIFF`.
- `src/tests/c4lc_m4std.c` — unsigned compares, division, shifts,
  wraparound, `unsigned long` and a CRC32 in a file that includes
  stdio.h and stdlib.h; golden `c4lc-m4std.txt` is gcc's and does not
  depend on the word size. test-c4lc runs it through `$(PREPROC_LC)`,
  as it has since c4lc's own preprocessor refused stdarg.h's
  function-like macro named without arguments (it accepts it since
  M7b), at 64 and 32 bits, plain and `-O`, and through
  `c4lc -P -D STDDEF_ONLY` (stddef.h alone); test-c4fc compiles it with
  c4fc's own `-P` and runs it, and `C4FC_GEN_SWEEP` holds that image to
  c4lc's.

### 14.7 `long long` on a 32-bit target (M8, 2026-10-20)

On a 64-bit target `long long` is the word, as before, so nothing there
changed. On a 32-bit target -- the browser's C4IX, `c4sp32`, and c4sc
inside C4IX -- it is now two words, `long long` (896) and `unsigned long
long` (960), the codes the parser makes only when `sys:wordsize` is 4.

- **A value is an address.** The VM's one register holds a word, so a
  long long is handled as a struct is: an expression of the type leaves
  the ADDRESS of its eight bytes (low word first) in A. A variable, a
  member, an element or `*p` is its own storage (`g:load!` emits
  nothing); a computed value goes to a temporary in the frame
  (`g:ltemp`), below the locals and block declarations, freed at the
  end of the statement that made it (`g:stmt`). How many a function
  needs is known only after its body, so its ENT is emitted as
  `(ENT (frame ID WORDS))` and `g:resolvecode` adds the temporaries at
  the end -- 0 for code without long long, whose bytes are unchanged
  (all of C4IX's 92 objects compile identically).
- **Stores** copy eight bytes with `MCPY`, which leaves the destination
  in A, so an assignment's value is the stored one.
- **Conversions.** A word becomes a long long where it is generated
  (`g:llval`, `g:llinto`): its low half, and for its high half the sign
  (an arithmetic `SHR` by 31) or 0 for the unsigned types and pointers.
  A long long becomes a word with `LI`, its low half (`g:convert!`,
  `g:sconv!`). An index, a shift count and a `switch` are words
  (`g:iexpr`); a condition tests both halves (`g:texpr`, `__c4ll_nz`).
- **Arithmetic** calls helpers written in C, `p:llsrc` in
  c4lc-parse.lisp: add, sub, mul (16-bit limbs), and, or, xor, the three
  shifts, signed and unsigned compares, div, mod, udiv, umod (shift and
  subtract, with a one-word fast path when both high halves are 0, and
  since 2026-11-13 a second for a divisor below 2^30: long division in
  as many bits a step as the remainder has room for beside the divisor,
  by the machine's own `DIV` and `MOD`, about 700 instructions where the
  bit at a time took 5,700 -- ROTT's fixed-point divisions, 9.8% of its
  demo), neg.
  `~` is inline. The parser reads them after any unit that says `long
  long`; they are static, registered when first called (`g:find`, kept
  in `g:llsyms` outside the scopes), and generated only then -- each
  helper's own calls come before its turn, so the order of `p:llsrc` is
  callers first. -O's dead-function pass keeps them as roots.
- **Calls.** A long long argument is two words, the high one pushed
  first so the low one is at the lower address, the parameter's
  (`g:params`, `g:pwords`: a function's ArgCount is in words). A long
  long result comes back through a pointer to the caller's temporary,
  pushed after the arguments: the callee's `return` copies through
  `LEA 2`.
- **Literals** with an `ll` suffix are read again in four 16-bit limbs
  (`lex:wide`), since a 32-bit compiler cannot hold them in one number:
  a `NumLL`/`NumULL` token, an `(llnum LO HI TYPE)` node, and the parser
  adds the helpers for one as it does for the keyword. Without the
  suffix a literal keeps 14.3's rule however large -- code written for
  the 64-bit word (c4sp's float library has `0x7FFFFFFFFFFFFFFF`) wraps
  to a word, as it always has.
- **Inlining.** A long long parameter of an inlined call gets a cast
  (`t:convty?`), so an int argument widens; a function returning long
  long is never spliced (T4), since its result is a temporary the
  splice's block would free.
- **Not done:** `printf`'s `%lld` on a 32-bit host (a long long argument
  is pushed as two words, which the runtimes do not read yet); a long
  long constant expression (array sizes, `case`); a long long returned
  through a function pointer not declared to return one. A pointer declared
  so has a signature type of its own (`p:newfnty`), as one returning a
  double has, so the call passes the result's temporary as a direct call
  does (2026-12-13: BearSSL's hash classes, docs/c4ix-tls.md). c4fc on a
  32-bit host refuses `long long`
  instead of giving it 32 bits; its parity with c4lc is held at 64 bits,
  where long long is the word in both.
- **Through function pointers** (2026-12-14, BearSSL's X.509 code and
  hash classes, docs/c4ix-tls.md). Two more, both at 32 bits only:
  - A function returning a float, a long long or a struct, used as a
    value (`fp = f`, `fp == f`), is its address (`g:vartype`). It was
    the function's first code word, so `fp = f` then `fp(x)` jumped to
    address 6.
  - A function pointer with parameters keeps their types, as one with a
    float among them always did (`p:fnptrdecl/2`, `p:someparams?`). So a
    call through it converts each argument as a direct call does. A long
    long passed to an int parameter is one word, and an int passed to a
    long long parameter is two. Before, both went as written, and every
    argument after them was a word off. BearSSL's `br_multihash_out`
    calls `hc->update(..., ctx->count & 127)` that way. At 64 bits
    every parameter is a word, so nothing changes there.
- **Test:** `src/tests/c4lc_ll.c`, golden `c4lc-ll.txt` from gcc (the same
  at 32 and 64 bits): literals and globals, every operator, unsigned
  division and compares, shifts by constants and variables, widening and
  narrowing, `++`/`--` and compound assignment, arguments and results,
  recursion (20!), struct members, arrays, pointers, conditions, and
  calls through function pointers in both directions. In
  test-c4lc at both sizes, plain, `-O` and `-minline`, and in
  `C4FC_GEN_SWEEP` and `C4SC_BACK_DIFF`.

Found on the way: c4fc had no compound assignment (`+=` and the rest
lexed, but its parser stopped at them). It now rewrites `L op= R` as
`L = L op R`, as c4lc does, and produces the same bytes.

### 14.8 What Wolfenstein 3D needed (M9, 2026-10-22)

The Wolf3D port (docs/c4ix-wolf3d.md) wrote around what c4lc lacked:
2-D arrays flattened by hand, file headers read a byte at a time, a
struct passed by pointer, and so on. These are now c4lc's, and c4fc's
where c4fc can follow, byte for byte, and the port is back to Wolf4SDL's
own source.

- **Several function declarators in one declaration**, `void A(void),
  B(void);`: a prototype ends at a comma as at a semicolon.
- **Array parameters**: `char *argv[]` and `int v[10]` are pointers, and
  `int m[][4]` is a pointer to a row (below).
- **Braces around a scalar's initializer**, `int y = { 7 };` and `const
  char *h = { "a" "b" };`, local or global.
- **A typedef inside a function** (c4lc only: c4fc has no typedef). It
  names its type to the end of the function; p:function puts the file's
  typedefs back after the body. A struct it defines is hoisted before the
  function, as a static local's global is.
- **A struct passed by value.** A parameter takes the struct's words
  (`g:pw`), the first at the lowest address, as a long long's do. The
  caller keeps the struct's address in a two-word temporary and pushes
  its words from the last (`g:structpush`); the temporary is free again
  once they are pushed. The callee's copy is its own storage (the symbol
  carries its bytes, as a local struct's does), so changing it changes
  nothing of the caller's. A function with a struct parameter is never
  spliced (T3, T4: `t:sparams?`), since a splice would hand it the
  caller's struct. The argument must be an lvalue of the parameter's
  struct type. Struct layouts now go first of all (`g:structpass`): the
  function passes count parameter words from them.
- **sizeof of an expression in a constant**: `sizeof(table) /
  sizeof(table[0])`, `sizeof(*menu)`, `sizeof x.member`, `sizeof msg`, in
  an array size, a case label or an initializer, over GLOBALS (c4fc's
  parser answers it for locals too). The parser now lays out a struct as
  it reads it (`p:slayout`) and keeps every global's type and size
  (`p:gvars`); `p:csizeofx` works the size out from the expression's type,
  as `g:sizeofx` does, without generating anything. The generator takes
  the parser's layout (`g:structdef`). In whole-program mode an extern
  array no unit defines and nothing uses -- Wolf3D's `CASSERT` -- is no
  longer an error; using it still is. (c4fc gives such an extern storage
  there, so the two differ on it.)
- **Arrays of arrays.** `T a[N][M]` is an array of N ROWS: a row is a
  type of its own in the struct band, M elements of T and exactly M times
  T's stride, with no members (`p:rowtype`). `p:arraysize` reads every
  dimension and `p:elemty` makes the element type of those after the
  first, innermost first, reusing a row already made. A row travels to
  the generator as a `structdef` node with two more fields, ELEM and
  COUNT. Used as a value, a row is the address of its first element: an
  index or a `*` that comes to a row decays it (`g:decay`) instead of
  loading, and `g:typeof` says so, so `a[i][j]`, `&a[i][j]`, `a[i] + 1`
  and passing `a[i]` all follow from the one-dimensional rules. `sizeof`
  of an index or a `*` is taken before the decay, so `sizeof(a[i])` is the
  row's. Initializers walk a row as an array of its elements: nested
  braces, strings for char rows, and a flat list (`int m[][2] = {1, 2, 3,
  4}`, whose row count `p:initsize` divides out). Globals, statics,
  locals, externs, struct members and parameters all take them.
- **Initializers computed at start-up** (c4lc only). C lets a global's
  initializer be any constant expression, and gcc folds floating point
  and an address plus an offset. c4lc folds neither: a float constant is
  its bits, and another unit's global is a patch that carries no offset.
  So a scalar global whose initializer is none of the forms `p:init`
  takes (`p:dyninit?`: not a string, `&NAME`, a lone NAME or float
  literal, or an integer constant expression) is set by `__c4lc_init`, a
  static constructor the parser writes after the unit, before the long
  long and float helpers so that the ones it calls are compiled. It
  stores through `*(T *)&NAME`, so a `const` global is set too. Wolf3D's
  `const float radtoint = (float)(FINEANGLES/2/PI);` and `fixed *costable =
  sintable+(ANGLES/4);` are two. Nothing can tell, short of another
  constructor reading the global first. The global itself is a zero word
  in the initialized data, a definition and never a constant (13.1).
- **C's struct layout.** A member starts at a multiple of its own
  alignment -- 1 for the one-byte types, 2 for the shorts, the word for
  the word-sized ones, min(8, word) for long long and double (as i386's
  gcc has it), a row's element's, a struct's own -- and a struct is as
  aligned as its most aligned member, its size rounded up to that. An
  array of structs steps by the struct's size (`g:estride`). So a struct
  laid over a file's bytes -- a map header, a font, a sprite -- matches
  them as it does under gcc, at both word sizes. The rule is `p:slayout`;
  every image in the repo was rebuilt with it.
- **`#pragma pack`**: `pack(n)`, `pack()`, `pack(push[, n])` and
  `pack(pop)`, as gcc takes them, between declarations. A member's
  alignment is capped at n (`p:palign`), and so its struct's, which the
  struct keeps wherever it is used later. Wolf4SDL's `wl_def.h` sets
  `pack(1)` for every struct after it, the file headers among them. The
  preprocessor passes the line on as a `PragmaPack` token and its
  arguments; with no `-P` the lexer does the same with what gcc -E left,
  and `p:pragmapack` settles push and pop. Every other pragma is still
  dropped.
- **Tests**: `src/tests/c4lc_m9.c` (c4lc and c4fc) and
  `src/tests/c4lc_m9lc.c` (c4lc only), goldens `c4lc-m9.txt` and
  `c4lc-m9lc.txt` from gcc, the same at 32 and 64 bits: sizes are printed
  in units of `long`, the word to both, or past a multiple of it. In test-c4lc at both sizes,
  plain, `-O` and `-minline`; `c4lc_m9` is in `C4FC_GEN_SWEEP`, both in
  `C4SC_BACK_DIFF`.

### 14.9 What Doom needed (M10, 2026-10-23)

docs/ports-feasibility.md measured what linuxdoom-1.10 needs from c4lc,
and its §8 put the fixes in order. Steps 1-5 are these, and with them
c4lc compiles all 59 of Doom's units as they stand, and the platform
stub. `doomprobe.c` (Doom's idioms, in the session notes' scan tools)
prints what gcc `-m32` prints, without its rewrites, plain, `-O` and
`-minline`. c4fc follows where its grammar reaches, byte for byte.

- **`register`** goes with `inline` (`p:dropids`). Alone before a name,
  as am_map.c's `register outcode1 = 0;`, it is C89's int: `register`
  followed by a name and then `=`, `,`, `;`, `[` or `)` becomes an `int`
  token (`p:implicitint?`).
- **Declarations of globals inside a block**: `extern int
  forwardmove[2];` and `void V_MarkRect(int, int, int, int);` in a
  function body. They are queued as a static local's global is and go
  just before the function (`p:blockexterns`, `p:localproto`), so their
  scope is wider than C gives them, which costs nothing: they allocate
  nothing. A prototype may share a line with locals.
- **Sparse switches.** A switch whose cases span `g:SWRANGE` (4096) or
  more -- or so much that the span wraps a 32-bit host's word, INT_MIN to
  INT_MAX -- is a chain of compares in the order the cases are written,
  not a jump table (`g:swchain`): `PSH; IMM c1; XOR; BZ case1`, then
  `PSH; IMM c1^c2; XOR; BZ case2` and so on, and a JMP to the default or
  the end. a holds the value XORed with the case at hand, zero on a
  match, so no branch leaves anything on the stack. st_stuff.c's
  `case AM_MSGENTERED:` is `('a'<<24)+('m'<<16)` plus a little. A dense
  switch keeps its table, byte for byte.
- **`&a[k]` as a scalar global's initializer**, `boolean *mousebuttons =
  &mousearray[1];`, is set at start-up as `a + k` is (14.8): `p:dyninit?`
  now passes anything after `&` but a lone name.
- **Casts in a constant expression**: `case (Uint32)KEY | (Uint32)MOD
  << 16:`, an enum value, an array size. `p:constcast` converts the
  operand as the generated code would (`p:convval`); a pointer type keeps
  the value.
- **Constants folded in a global's brace list.** An element that none of
  `p:init`'s forms takes -- a cast, an address plus an offset, floating
  point -- is parsed as an expression and folded (`p:foldleaf?`,
  `p:cfold`), as gcc folds it:
  - integers by `p:tfold`, as `p:const` folds them;
  - an address as a global's name and a byte offset: `&S_sfx[sfx_pistol]`
    (a table naming its own element: `p:curgv` is the global being
    initialized), a row `seq[0]` of an array of arrays, `&a[k][j]`,
    `hold.arr`, `&s.m`, `a + k`, `(int *)&x`, `(long)"str"`, `"abc" + 1`.
    It is `(gaddr NAME OFF)` or `(sadr STR OFF)`, and the generator's data
    patch carries the offset: a `dglo` patch gains a fourth field. For
    another unit's data the patch is a symbol's (type -5), which has no
    room for one, so the offset is left in the data word and c4rlink adds
    it when it resolves the symbol (zero, as before, for the symbol
    itself);
  - floating point exactly: a value is a rational over the lexer's big
    integers (`lex:bmul` and the rest, with `p:badd`, `p:bmul`, `p:bdiv`),
    and after every operation it is rounded to float or double as C
    rounds, through the lexer's own `lex:fpscale` (`p:ratround`). So
    `-.867*R` for an int member is what gcc makes of it, and `0.1f + 0.2f`
    has a float's bits. The result is `(fval FLT)`, which `g:fpinit`
    converts to the member's type: a float's or a double's bits, or the
    integer C's conversion makes of it.
  A scalar global's initializer still goes through `p:dyninit?` to
  start-up when it is more than `p:init` takes; only a lone float literal
  of the other type, `float mouse_acceleration = 2.0;`, or one
  initializing an integer, is now converted at compile time rather than
  refused (`p:fvalinit`, `p:litrat`).
- **Tests**: `src/tests/c4lc_m10.c` (c4lc and c4fc) and
  `src/tests/c4lc_m10lc.c` (c4lc only: typedefs, floats, start-up),
  goldens `c4lc-m10.txt` and `c4lc-m10lc.txt` from gcc (`-std=gnu89`, for
  the implicit int), the same at 32 and 64 bits; in test-c4lc at both
  sizes, plain, `-O` and `-minline`. `c4lc_m10` is in `C4FC_GEN_SWEEP`,
  both in `C4SC_BACK_DIFF`.
  `c4lc_m7ext_a.c` gained `&shared_s[1]` over another unit's array,
  linked by c4rlink at both sizes.

### 14.10 A typedef of an array type (M11, 2026-10-23)

Step 6 of docs/ports-feasibility.md §8, for doomgeneric's `sha1.h`,
`typedef byte sha1_digest_t[20];`. c4lc only: c4fc has no typedef.

- `typedef T NAME[N]` (and `[N][M]`) names a **row** (14.8): N elements of
  T, of N times T's stride, which stands for the address of its first
  element wherever its value is used. That is C's array, and `sizeof` of
  the type is the row's size.
- A declarator of a row's type with no brackets of its own -- a global, a
  local, a member -- is laid out as the array it is: `digest_t d;` is
  `byte d[20];`. `p:arraysize/t` reports the row's count, and `p:elemty`
  then gives its element, so every site that took `T name[N]` takes it.
  With brackets of its own, `digest_t ds[3];`, it is an array of rows, as
  `byte ds[3][20]` is.
- A parameter of a row's type is a pointer to its element, as `T p[N]`'s
  is. A pointer to one, `digest_t *p`, steps a row at a time.
- Tests: `c4lc_m11lc.c` (globals, an extern, struct members, parameters,
  `sizeof`, a 2-D typedef, a pointer to one, `memcpy` over one), gcc's
  golden, the same at 32 and 64 bits; in test-c4lc at both sizes, plain,
  `-O` and `-minline`, and in `C4SC_BACK_DIFF`.

### 14.11 What OpenTyrian needed (M12, 2026-10-23)

Steps 8-10 of docs/ports-feasibility.md §8, and what OpenTyrian then
turned up. c4lc only: c4fc has no typedef, so most of this cannot be
written there.

- **Declarations in `for`.** `for (int i = 0, j = 2; ...)` (`p:forstmt`)
  is the loop wrapped in a block that starts with a `declstmt`. The names
  are scoped to the loop, an outer `i` is shadowed and comes back after
  it, and loops can nest.
- **Structs returned by value.** A function that returns a struct takes
  a hidden last argument: where to put it (`g:sret?`). This is how
  `long long` is returned (14.7).
  - The caller passes a temporary of its own frame (`g:ltempw`), so each
    call, a recursive one too, has its own.
  - `return E;` copies E there with `MCPY`.
  - The value can initialize, be assigned, be a member access
    (`mk(6).b`), be an argument to a struct parameter, or be returned
    again (`g:sval`).
  - A struct initializer can also be a struct expression: a variable, a
    member, a call.
- **Compound literals.** `(T) { ... }` is a hidden local, `$clN`, which
  is initialized where the literal is, each time it is reached, and then
  is an lvalue (`p:cmpdlit`, the `cmpd` node). A function that has one
  is never inlined (attribute bit 128, `t:noinline?`): its frame is not
  the caller's. OpenTyrian's `MemReader` returns a struct literal, and
  its `demo.c` passes an array literal.
- **`sizeof` of a local array in an array size**, `int parents[sizeof
  menus / sizeof *menus]` (`p:lvars`). `sizeof` of a static local
  reaches it through its renamed global, `FN.NAME`.
- **A parenthesized declarator**, `unsigned int (i)` (`p:unparen`).
- **`&A`, A an array of a row's shape (a typedef's, 14.10),** is a
  pointer to that row, as C's `&A` points at the whole array
  (`g:addrty`, `g:arrrow`). OpenTyrian's `JE_gammaCorrect(&colors)`,
  `colors` a `Palette`, `SDL_Color[256]`, indexes `(*colorBuffer)[x]`.
  As a pointer to a pointer, that read the palette's first bytes as an
  address.
- **A scalar local's initializer with a float on one side converts**, as
  an assignment's value does (`g:fpinit/conv`). Before this,
  `int t = c * r;` with `r` a float, and `float f = i;`, stored the other
  type's bits. OpenTyrian's `JE_gammaCorrect_func` is the first of those,
  and its palettes faded to white. A global's initializer was already
  right: it is folded (`p:fvalinit`).
- **Lexer quirks.** c4cc's escapes (section 5, L10) were kept unless
  `-conforming` was given (until 2026-12-17, §14.20). OpenTyrian is built with it, because a `switch` on `'\n'`
  and `10` was a duplicate case.
- Tests: `c4lc_m12lc.c`. It covers the `for` forms, struct values in
  every position above, recursion, compound literals (one in a loop, made
  afresh each time), `sizeof` of a local, and initializers that convert.
  `c4lc_m11lc.c` covers `&A` of a typedef'd array. Both have gcc's
  goldens, the same at 32 and 64 bits. They run in test-c4lc at both
  sizes, plain, `-O` and `-minline`.

### 14.12 What Rise of the Triad needed (M13, 2026-10-24)

Steps 11 and 12 of docs/ports-feasibility.md §8, for icculus.org's port.
c4lc only.

- **K&R definitions**, `int CompareHeights(s1p,s2p) visobj_t **s1p,**s2p;`
  (`p:krdecls`). The declarations between `)` and `{` give the parameters
  they name their types; one no declaration names stays an int, as C89
  has it. `T name[]` there is a pointer to T, as in a prototype.
- **`int + pointer`** is the pointer's (`g:bintype/2`) and is generated as
  `pointer + int` (`g:binary`). Rise of the Triad writes
  `*(dest+bufferofs) = pixel;` with `dest` the int.
- **A pointer to a function pointer**, `T (**pf)(args)` (`p:fnstars`,
  `p:fnty`): each `*` after the first adds a pointer to the word a function
  pointer is. A call through `(*pf)(x)` calls what `pf` points at. The
  parser used to drop the `*` of `(*fp)(x)` whatever `fp` was; the
  generator now drops it only where the operand is not a pointer
  (`g:calltgt`).
- **A string that fills its array exactly**, `char SaveName[13] =
  "rottgam?.rot\0";`. Its NUL is dropped, as C says, instead of "string
  does not fit".
- Tests: `c4lc_m13lc.c`, with gcc's golden (C89, for the K&R
  definitions), the same at 32 and 64 bits. It runs in test-c4lc at both
  sizes, plain, `-O` and `-minline`, and in `C4SC_BACK_DIFF`.

### 14.13 What Simon Tatham's Puzzles needed (2026-11-07)

Forty games and a core of 23 units (`games/puzzles`). `src/tests/c4lc_puz.c`
checks each of these, its golden gcc's, at 32 and 64 bits, plain, `-O` and
`-minline`. It is c4lc only.

- **`_Bool`**, a type code past the float band (`p:BOOL`), and a predeclared
  name rather than a keyword, so a unit that never says it pays nothing. It is
  a byte, and whatever is stored in one becomes 0 or 1: `bool b = x & 256` is 1,
  where `unsigned char` would make it 0 and a word-sized `int` would make it 256,
  which is not `== true`. It converts at an assignment, a compound assignment,
  a `return`, a cast, a local's initializer and a prototyped argument, from a
  float by comparing with 0.0 and from a long long by both its words. An argument
  through a function pointer does not convert, as it never has. A long long
  stored in one with no cast converts by both its words too (14.35); it used
  to be refused rather than cut to its low word. A global's constant
  initializer stays as written.
- **Function pointers with floats in their signatures** (`p:FN0`, `p:fnsigs`).
  `float (*anim_length)(...)` used to be refused, and every unit of the
  collection declares it. A pointer that returns or takes a float or a double now
  gets a type of its own, 64 apart past `_Bool`, with its return and parameter
  types beside it. The call has that return type, and converts its arguments.
  That matters more than the return: midend.c passes `0.0` for a `float`
  parameter, and as written that is two words, which moved every later argument
  and blanked the display with no error at all. Every other function pointer stayed
  an `int`, its list skipped token by token; since 14.25 one that returns anything
  but an `int` or a `char` has such a type too.
- **A variable named like a typedef**: `tdq *tdq = snew(struct tdq);` and
  then `tdq->queue`. A local or a parameter hides the typedef from its
  declaration to the end of its block (`p:shadow`), and a block now restores
  `p:typedefs` as a function did.
- **A tag defined again in a function** (Mines' `struct grid { ... } g`): if the
  unit has already defined that tag, the function's is another struct until the
  function ends (`p:lstruct`). A tag not yet defined is not new, so a pointer
  declared before its local definition stays the same struct.
- **A pointer to a struct never defined** can be compared. `g:binary/2` asked
  for the element's size before it knew the operator was `+` or `-`.
- **A whole struct as an element** of a local aggregate's initializer
  (`g:lstruct`, Penrose's `Point tilevertices[4] = { tri->vertices[...], ... }`):
  when the item's type is the element's, its bytes, not its first member.
- **`(*(fns[]))`**: the extra parentheses, in `p:fnptrdecl`.

**Not done**, and changed in the game instead (`range.c`, its only change):
bitfields, and a function typedef, `typedef move *(reasoning)(...)` then
`static reasoning f;`.

### 14.14 Initialised locals from a template (2026-11-11)

Duke Nukem 3D's `CONFIG_WriteSetup` showed what an initialised local cost:
`char commmacro[] = COMMMACRO;` ("CommbatMacro# ") was fifteen times `LEA`,
`IMM n`, `ADD`, `PSH`, `IMM b`, `SC` -- seven instructions and ten words a
byte, as if it were written `s[0] = 'C'; s[1] = 'o'; ...`. Every element
past the initializer was stored as a zero the same way, so `char
buf[256] = "x";` was 256 stores, and a brace list of numbers four
instructions a word.

Now (`g:ltemplate`, c4fc's `LTEMPLATE`) the constants are laid out in the
data as the local's first bytes and the declaration copies them in:

```
LEA base; PSH; IMM <template>; PSH; IMM L; PSH; MCPY; ADJ 3
```

`MCPY` is memcpy's opcode, which struct assignment already uses, so it
needs no libc and works under `-fno-builtin`. Then, if more than `g:LTAIL`
(8) words of zeros follow the template, one `MSET` clears them; a shorter
tail is copied with the rest. What is no constant -- an expression, a
long long, a float, a struct value -- is stored after the copy, as before.

- **What goes in**: a number for an integer or a pointer, and a string's
  address for a pointer. The string is placed in the data ahead of the
  template, which holds a data patch (`ddata`) to it, as a global's
  initializer does. The template ends at its last nonzero byte.
- **Both forms**: a plain array of numbers or a char array's string
  (`g:linitarr`; c4fc's `n_linit`) as records made from its elements, and
  a brace list (`g:localaggr`; `n_lagg`) from the records its walk makes.
- **When**: the stores have to weigh `g:LTMPL` (8) or more, a word's store
  1, a byte's 2 and a 16-bit one's 4 (`g:lweight`, c4fc's `LWEIGHT`): eight
  words, four bytes, two shorts. The records must ascend without
  overlapping -- a designator that goes back is only right stored in order
  -- and the template may not be sparse, over four words a constant
  (`{1, 2, 3, 4, [999] = 5}` stays an `MSET` and five stores).
- **c4fc** makes the same template at the same place in its region 2 (the
  data a function's code reaches), with the same patches in the same order,
  and test-c4fc compares the bytes. Making c4lc_linit.c agree also found
  `char d[16] = "";` and `= {}` compiling to nothing in c4fc, which made no
  `n_linit` without values; it zeroes the array now, as c4lc does.

**The threshold was measured**, a 32-bit image by `c4lc -O`, a function
with one initialised local called two million times by libjs (`cli.js -s`),
the bare loop taken off:

| local | image bytes, stores / copy | cycles a call | ns a call (libjs) |
|---|---|---|---|
| `int a[2]`  | 100 / 120 | 18 / 18 | 60 / 180 |
| `int a[3]`  | 124 / 124 | 22 / 18 | 100 / 185 |
| `int a[4]`  | 148 / 128 | 26 / 18 | 105 / 200 |
| `int a[6]`  | 196 / 136 | 34 / 18 | 150 / 190 |
| `int a[8]`  | 244 / 144 | 42 / 18 | 185 / 164 |
| `int a[16]` | 436 / 176 | 74 / 18 | 355 / 169 |
| `char a[2]` | 100 / 98  | 18 / 15 | 84 / 155 |
| `char a[3]` | 140 / 99  | 25 / 15 | 135 / 155 |
| `char a[4]` | 180 / 100 | 32 / 15 | 155 / 140 |
| `char a[8]` | 324 / 104 | 57 / 15 | 310 / 155 |

The copy is smaller from three words or two bytes, and runs fewer
instructions from two. But libjs leaves its fast loop for `MCPY` and `MSET`
(they return `STOP.BUDGET`), and one costs as much time as some 35 plain
instructions, so the stores are kept below eight words or four bytes,
where the copy is no slower there either.

Whole functions, old and new:

| function | cycles a call | ns a call (libjs) |
|---|---|---|
| `char s[] = "CommbatMacro# "` | 114 / 29 | 570 / 200 |
| `char s[64] = "abc"` | 407 / 26 | 1730 / 260 |
| `int a[64] = {1, ..., 16}` | 266 / 26 | 1030 / 250 |
| `struct { int; char; short; char *; } p = {...}` | 62 / 19 | 385 / 155 |
| `int a[4] = {1, 2, 3, 4}` (kept) | 26 / 26 | 110 / 105 |

Images, compiled as the build compiles them, old and new:

- **Duke Nukem 3D** (`duke3d.c4r`, 32-bit, `-O -g -mfuse`): 4,701,063 to
  4,683,027 bytes, 18,036 fewer, from six units: game.c 8,784, player.c
  5,436, menues.c 1,448, config.c 1,081, premap.c 671, actors.c 616.
  config.c is 3,421 instructions after c4opt and now 3,229: each of its two
  `commmacro` initializers was 105 instructions and is 8.
- **The C4IX kernel** (`c4ix.c4r` and the 32-bit one): byte-identical. No
  local of it has an initializer that weighs enough.

Tests: c4lc_linit.c (c4lc and c4fc, in test-c4fc's sweep and
test-c4sc-back) and c4lc_linitlc.c (c4lc's alone: long longs, floats,
struct values and compound literals beside a template, typedefs, `_Bool`),
each against gcc's golden at 32 and 64 bits, plain, `-O` and `-minline`.

### 14.15 Bit-fields (2026-11-27)

For Blood's C++, through c4cxx (docs/c4cxx-plan.md §3.9): Blood-RE's
`XSPRITE`, `XSECTOR` and `XWALL` are about 240 bit-fields, read straight
from the map files. c4fc has them too, with the same images.

- **Layout.** A member `T name : W` is W bits of a *unit* of `T`'s size.
  Its record has a sixth element, `(USIZE BITOFF WIDTH SIGNED BOOL)`
  (c4lc-parse's `p:bfrec`). `OFF` is the unit's offset, and `TYPE` is the
  type of the field's value: `int`, unless the field is unsigned and as
  wide as the word. The types are the integer ones (`_Bool` included,
  `long long` not). There are two layouts, as gcc has two:
  - **gcc's (i386 System V)**, by default. A field starts at the next bit,
    unless it would cross a boundary of its type's alignment; then it starts
    at that boundary. `T : 0` moves to the next boundary, and an unnamed field
    adds nothing to the struct's alignment. A `#pragma pack` that lowers a
    field type's alignment is refused: gcc packs the bits across the units
    then, and Blood's packed structs are laid out by the other rule.
  - **MSVC's, under `-mms-bitfields`** (gcc's `-mms-bitfields`, which
    Blood's host build uses). A unit holds the fields that follow while
    they are of a type of its size and fit. Any other member, or `T : 0`,
    closes it. A `long long` or `double` in a struct is then aligned to 8.
- **Reads.** The unit is loaded unsigned (`LCU`, `LHU`, `LI`), shifted
  left until the field's top bit is the word's, then right by the word
  less the width, with `SHR` or `LSR`. That extends a signed field's sign
  and zeroes an unsigned one's, with no mask.
- **Stores.** The unit is loaded, the field's bits cleared, the new bits
  (converted, cut to the width, moved up) ORed in, and the unit stored.
  The value, when anyone wants it, is the field read back from that unit:
  `(f.a = 15)` is what `f.a` holds. When the right-hand side may store
  (an assignment, `++`, a call: `g:bfstores?`), the unit's address and the
  new bits go into a two-word temporary first, and the unit is read after
  them. Otherwise `f.a = f.b = 7` would write back a stale `b`.
- **`op=`, `++` and `--`** put the unit's address in a temporary,
  `(bftemp OFF BF TYPE)`, and are a store of the value worked out. `x++`'s
  value is the new one, stepped back and cut to the field again.
- **Initializers.** A global's bit-field initializer is an integer
  constant, merged into its unit's bytes. A local's (Blood's `EVENT evn =
  { a1, a2, 0, 0 }`) is any integer expression, recorded as `(bf TYPE
  UNITOFF ITEM BF)` and stored like an assignment once the local is zeroed.
  A list that holds one is never made a template (§14.14), since its
  fields share their units' offsets.
- **Refused:** `&` and `sizeof` of a bit-field, a named field of width 0,
  a field wider than its type, `++` or `--` of a `_Bool` field.

Tests: `c4lc_bf.c` checks what fields hold and give back against gcc's
golden at both sizes, plain, `-O` and `-minline`. `c4lc_bfl.c` checks the
layouts at 32 bits: each field's bits are set alone and the bytes printed,
once by gcc's rule and once with `-mms-bitfields`, against gcc `-m32
-mms-bitfields`. test-c4fc holds c4fc's images of both to c4lc's.

### 14.16 Pointers to arrays, and an extern struct never defined (2026-11-27)

Two more things Blood's C++ (through c4cxx) needed of c4lc, and c4fc has
them too:

- **`T (*p)[N]`** and the cast `(T (*)[N])`: a pointer to an array. That is
  a pointer to a row (M9), the type the stars made, wrapped innermost
  dimension first, as `p:elemty` does (`p:arrptrdecl`; c4fc's
  `FNPTR-DECL` reads `LAST-TY`, which `STARS` leaves, and its callers
  `FN-TY`). Blood's `screen.cpp` has `static byte (*gammaTable)[256]`, set
  by `(unsigned char (*)[256]) gSysRes.Lock (pGamma)`.
- **`extern struct S x;` with S never defined** (view.cpp's `extern AISTATE
  handIdle;`): under `-c` its symbol was made with S's size, which made
  the generator stop. It now has no bytes, as c4fc gives it none. Its
  address is all a unit can take. A whole program still differs: c4fc
  gives such an object storage, and c4lc none.

Tests: `c4lc_rowptr.c`, against gcc's golden at both sizes, plain, `-O`
and `-minline`, and compiled with `-c`. test-c4fc holds c4fc's `-c`
objects of it to c4lc's.

### 14.17 Watcom's char and enums, anonymous members, linkage (2026-11-27)

What Blood on c4lc needed (docs/c4cxx-plan.md 4.11, M7). Its host build
gives gcc `-funsigned-char`, and `-fshort-enums` for Blood's own units,
because Watcom's char was unsigned and its enum as small as its values.
c4lc now takes both flags, and c4fc does too, to the same bytes:

- **`-funsigned-char`** (`p:uchar`, `gen:uchar`): plain `char` is
  `unsigned char` (`p:specdone`; `void` stays `char` as it always was), and
  a string literal is an `unsigned char *`, so `"\xff"[0]` is 255. A
  character constant was already its byte, 0 to 255. Without the flag
  nothing changes. c4fc: `UCHAR`, in `(BASE-TYPE)` and `CT n_str`.
- **`-fshort-enums`** (`p:shortenums`): an enum's type is the smallest that
  holds its constants -- unsigned char, unsigned short or unsigned int
  when none is negative, else signed char, short or int, as gcc's flag
  has it -- and its tag keeps that type for `enum TAG` without a body
  (`p:enumtag`, `p:enumfit`; the latest tag of a name first). The
  constants stay ints. c4fc: `SHORTENUMS`, `ENUM-SPEC`, `ENUM-FIT`,
  `ET-FIND`.

And three things of C that Blood's C units have, c4lc only:

- **Anonymous struct and union members** (C11): chocolate-blood's
  `a_asm.c` has `union { uint16_t lw; struct { uint32_t l, h; }; uint64_t
  m; }`. A member with no tag and no name is laid out as any member, named
  `@`, which no source can say, and a member lookup that misses looks
  through it, adding its offset (`p:findrec`, `g:mfind`). An initializer
  gives it its own braces, as gcc's does. c4fc has none (it stops at the
  member: "unexpected token").
- **A function declared static is static**, its definition saying so or
  not: Blood's `aibat.cpp` and `aiboneel.cpp` each have `static void
  MoveToCeil (SPRITE *, XSPRITE *);` and then `void MoveToCeil (...) {
  ... }`, which c4lc exported from both, and c4rlink kept one
  (`p:staticfns`, `p:deflinkage`).
- **`extern` on a definition** changes nothing: `a_asm.c` writes `extern
  void setupqrhlineasm4 (...) { ... }`, whose symbol was an import.
- **Multi-character constants** under `-conforming` are gcc's, in c4lc
  and c4fc both (`lex:charval`, lex.f's `T-CHAR`): each byte is shifted
  in from the right and the last four are kept, so `'ab'` is `0x6162` and
  `'\x1aMED'` is `0x1a4d4544`. They were their last byte, as c4cc's are,
  which stays the rule without `-conforming` (c4lc-tokens.txt). Blood
  signs its demos `'\x1aMED'` and checks the signature before it plays
  one, so c4lc's Blood played none. M7's first test did not see it: it
  passed `-nodemo`, under which Blood plays no demo at all, the one named
  by `-playback` included (blood.cpp), and so compared the title screen
  and the menu. A one-byte constant is still its byte, 0 to 255.

Tests: `c4lc_uenum.c` (both flags, and multi-character constants) and
`c4lc_anon.c`, against gcc's goldens at both sizes, plain, `-O` and
`-minline`; `c4lc_linka.c` and `c4lc_linkb.c`, two units linked by c4rlink
at both sizes ("a 2 b 3"). test-c4fc holds c4fc's images and `-c` objects
of `c4lc_uenum.c` to c4lc's, without its typedef (`-D NOTYPEDEF`).

### 14.18 The editors' gaps (E1, 2026-12-11)

What the probe for vi, nano, mc, vim and their libraries found c4lc
refusing (the plan's section 3, C1-C10; one-construct units in helios
`~/gate/editors/probe/t/gaps*`). The ports build with c4lc only, so c4fc
has the two that are shared code (C4, C10) and none of the rest:

- **C1, a declarator in parentheses that group nothing.** glib writes `int
  (g_bit_nth_lsf) (gulong mask, gint nth_bit);` for every function a macro
  may stand in for, vim `char_u *(names[])` and, in a struct and as a
  global, `char_u *((*fn)(expand_T *, int))`. After a declarator's stars,
  `( D )` with D starting with a name (no typedef's) or another `(` is
  taken out of the token stream, and D read as if written without it
  (`p:unparen`, called by `p:stars`): only a `*` inside could bind less
  tightly than what follows, and `(*` is left to the function pointer
  declarator. It replaces M12's `(name)`, which took a lone name and only
  in a block. Not taken: `int (*a[3]);`, a pointer declarator in
  parentheses with nothing after them ("parameter list of a function
  pointer expected"), which none of the sources writes.
- **C2, `_Static_assert (CONST, "message");`**, at file scope and in a
  block, and `static_assert`, C23's spelling (`p:sassert`): the constant
  is worked out by `p:const` and must not be 0, or the compile stops with
  "static assertion failed: message". The message may be left out. Not in
  a struct's members.
- **C3, offsetof in a static initializer** (ncurses's `lib_screen.c`,
  glib's `gbytes.c`): libc.h's `((int)&((T *)0)->m)`. `p:constaddr` had it
  in constant expressions; a global's initializer goes through `p:cfold`,
  whose `p:cflv` wanted a named object under the `->`. From a constant
  pointer, `(int ADDR TYPE)`, a member's address is now that number plus
  the member's offset, an element's plus the index times the element's
  size, and an array member decays to it (`p:cflv`, `p:cfdecay`).
- **C4, a comment over a backslash-newline inside a `#define`** (glib's
  `gmacros.h`, which every glib unit includes). The lexer splices a
  backslash-newline outside comments; inside one it counted a new line,
  which ended the directive in the middle of the comment. In the
  preprocessor's mode `lex:skipblock` now counts it as a splice (c4fc's
  `SKIP-BLOCK`, through `CMT-SPLICE?`, the same).
- **C5, a label just before `case` or `default`** (mc's `hotlist.c`, `l1:
  case 3:`): the label labels an empty statement, and the switch's body
  reads the case as its next item, as it does a label before `}`.
- **C6, a block's brace list that calls a static function, under `-O`**
  (mc's `QUICK_*` dialog macros, `.text = fit(lab(cur), 25)` in a union in
  a struct in an array, in an inner block). T2's walk for what a body
  refers to (`t:refs`) took a list's head for an operator, and a brace
  list's items are a list of lists, so the first item was never looked
  in. A function only it called was dropped as dead, and the generator
  said "undefined identifier". A list headed by a list is walked whole now.
- **C7, `__builtin_alloca` under `?:`, `&&`, `||` or a comma, or more than
  once in a statement** (glib's `g_alloca0(n)`, `(n) == 0 ? NULL :
  memset(alloca(n), 0, n)`, and `g_newa0` over it in `goption.c`). The
  allocation still cannot happen in the middle of an expression
  (busybox-port.md section 9, O4: sp may only be moved with nothing of the
  expression on the stack), so each is made ahead of the statement, in the order they
  are written, and its address kept in a temporary for the call to read
  (`g:allocahoist`, `g:allocatab`). One that might not be evaluated must
  have a size whose working out has no effects and cannot fault: names,
  constants, sizeof, casts and arithmetic, division only by a constant
  other than 0 (`g:allocapure?`); so must two written alike. Such an
  allocation takes its words whether or not its operand is evaluated,
  which is no matter to an alloca: its memory is the frame's until the
  return either way. A statement with one alloca, not under any of those,
  compiles to the bytes it always did. Still refused: an alloca in a `return`, an
  `if`'s or a loop's condition. c4fc is unchanged, so it refuses these.
- **C9, where an error is.** c4lc numbers every file it reads, `-g` or not
  (`lex:locs`; the sizes and CRCs `-g`'s map wants only with `-g`,
  `lex:srcmap`), so a parse error says "c4lc: FILE:LINE: ...", the file
  compiled too, and a header's own line where it said a line with no file;
  in a source gcc -E has been through, the markers' file and line. The
  preprocessor's messages say the directive's or the macro's place
  (`pp:at`), and the generator's the function's, "(in function f,
  FILE:LINE)" (`p:fnat`). With the markers honoured, `#line` now sets
  `__LINE__` without `-g` too, as gcc has it.
- **C10, where c4fc's errors are.** Most of its messages gave no place.
  Each in pp.f, parse.f, gen.f, types.f and tree.f now ends " at
  FILE:LINE" (`.AT`): the token the parser is at, or the one the
  preprocessor's walk took last (`WHERE-T`). Those that had `.WHERE`
  already keep it. Messages from after the parse (emit.f's "a function was
  called but never defined") still give none.
- **C8, variable-length arrays**, was left: an alloca would do the
  storage, but `sizeof` of one and its storage given back at the end of
  its block, in a loop, would not be C's. None of the four programs needs
  one.

The probe run again with these (the plan's section 3 has the counts) met
three more, all done here:

- **`sizeof` over a parameter, and through `&`, in a block's constant**:
  glib's `g_clear_pointer (&dir->dirp, closedir)` asserts `sizeof *(&dir->
  dirp) == sizeof (gpointer)`, by `_Static_assert` or, through c4lc's own
  preprocessor (gmacros.h's other arm), as an array's size in a typedef.
  `p:lvars` had a function's locals for `p:gvar`; it starts with its
  parameters now (`p:pvars`), and `p:ctyof` takes `&X`, a pointer to X's
  type, unless X is an array (`p:carray?`), whose type here is its
  element's pointer.
- **`#warning`** (gmain.c, through c4lc's preprocessor) is passed over, as
  c4fc's `D-NOP` always did.
- **A long long constant at 32 bits is all of its 64 bits**: gtree.c's
  `_Static_assert (((1ULL) << (40 - 2)) >= 4294967295U, ...)` failed,
  since `p:const` folded in the target's word and the shift lost its top.
  `#if` already had 64-bit values on any word, as four 16-bit limbs
  (busybox-port.md section 9, O2); that arithmetic moved from c4lc-pp to
  c4lc-lex as `w64:`, since a compile without `-P` loads no preprocessor.
  At 32 bits a long long literal, or a cast to long long, is now such a
  value, typed `p:LL` or `p:ULL`; an operator with one works on 64 bits,
  the other operand converted to long long as C converts it (`p:wstep`,
  `p:widen`); `!`, `&&`, `||` and `?:` test all of it (`p:cz?`). The whole
  constant is a word again at the end (`p:narrow`): its low word, int or
  unsigned long, as converting it to what it sizes or labels does. So a
  literal wider than a word is no longer refused there, and `_Static_assert`
  tests all 64 bits (`p:constw`). A static initializer's long long
  (`p:cfold`) is as it was. At 64 bits a long long is the word, and none
  of this is reached.

Tests: `c4lc_edgaps.c` (C1-C7, and the three above) against gcc's golden at both sizes, plain,
`-O` and `-minline`; `c4lc-where.sh lc` (C9: c4lc.lisp and c4sc-host32, a
header two deep, the file, the generator, the preprocessor, gcc -E's
markers) in test-c4lc, and `c4lc-where.sh fc` (C10) in test-c4fc, which
also holds c4fc's preprocessor to c4lc's on `c4lc_edgaps.c`.

### 14.19 What the post-quantum key exchanges needed (S8, 2026-12-13)

Dropbear's sntrup761 and ML-KEM-768 (docs/c4ix-ssh.md, S8) were held to
gcc's answers piece by piece (helios `~/gate/sshpq/kat/`: `pqt.c` runs
sntrup761.c's own functions on fixed inputs, `mlkt.c` libcrux's KEM on a
fixed random stream, each digested at every step). ML-KEM-768 needed
nothing: libcrux's header compiles and agrees with gcc at both sizes. Its
"undefined identifier" in S0 was gone after the M7b and E1 fixes. sntrup761
found two things, one at each size.

- **C's types for literals, under `-conforming`.** sntrup761's
  `uint32_divmod_uint14` divides `0x80000000 / m`. C makes that literal
  an `unsigned int`; c4's rule (14.3) keeps a hex literal a signed int
  however large, so at 32 bits it was -2^31 and every quotient was wrong
  (key generation never divides, which is why the keys matched gcc's and
  the encapsulation did not). `-conforming` now gives a literal the first
  of C's types that holds its value, int being 32 bits as gcc's is
  (`lex:ctok`, `lex:cnums`). On a 32-bit target: hex or octal from 2^31 to
  2^32-1 is `unsigned` (`unsigned long` with an `l`), decimal there is a
  `long long`, and anything past 32 bits is a `long long`, unsigned when
  its top bit is set or it says `u`, `l` or no `l`. On a 64-bit target,
  where int and long are the word: hex or octal from 2^31 to 2^32-1 with
  no suffix is `unsigned` (32 bits there too), and past 2^63 `unsigned
  long`. Without `-conforming` nothing changes; the helpers c4lc splices
  in itself (`p:llsrc`, `p:fpsrc`) are lexed without it. c4fc's
  `-conforming` is still the escapes only, since c4fc is never given a
  `-conforming` source (its sweeps go through `gcc -E`).
- **An exact `int32_t` at 64 bits.** At 64 bits `int` is the word, and so
  was `int32_t`, so nothing wrapped at 32 bits. sntrup761's constant-time
  helpers depend on it: `crypto_int32_smaller_mask` computes `x - y` and
  reads the sign of the 32-bit result, `crypto_int32_minmax` passes a
  64-bit difference to an `int32` parameter to cut it, and
  `crypto_sort_uint32` flips each `uint32`'s top bit and sorts the words
  through an `int32 *`, as signed. c4lc now has `__c4_int32`, a signed
  type of exactly 32 bits: a typedef the parser starts with (as `_Bool`),
  `int` on a 32-bit target and, on a 64-bit one, a code of its own,
  `p:I32` / `g:I32` (1024960, the last a struct could have had, just
  below the float band, so everything from there up is "past the
  structs"). It is kept as `unsigned` is (14.1), in a word, but
  sign-extended instead of masked:
  - every load extends the low 32 bits (`LI`, then `SHL 32`, `SHR 32`), so
    a `uint32_t`'s bits read through an `int32_t *` are negative when the
    top one is set;
  - a conversion to it from anything wider extends: a cast, an assignment,
    a return, and so an argument, since a parameter's slot is loaded as
    its type;
  - a result that can leave the range is extended again: `+ - * << /`,
    unary `-` (`-(-2^31)` is -2^31), and the value of `++x` and `--x`.
    `& | ^ ~ >>` and the compares need nothing;
  - the usual arithmetic conversions give it a rank of its own: int32
    with int32, or with anything narrower (`char`, `short` and their
    unsigned kinds, `_Bool`, which C promotes to its 32-bit int), is
    int32; with `int`, the word (gcc's `long`), it is `int`; with
    `unsigned` it is `unsigned`, as in C. A literal that fits in 32 bits
    counts as gcc's 32-bit int against it (`g:lit32?`), so `x + 1` wraps
    as gcc's does, and sntrup761's `q * (...)` (`q` a macro's 4591) is
    int32 arithmetic. A constant expression the parser folds (`p:tfold`)
    has only types, not literals: `K + 1` there, `K` a `static const
    int32_t`, is the word's, which differs only where C's would overflow;
  - constants fold the same way otherwise (`p:tfold`, `p:convval`), and
    `-minline` keeps the conversion of a spliced argument (`t:convty?`);
  - `sizeof` is the word, as `unsigned`'s is, and a struct lays it out as
    a word. A bit-field may have it (up to 32 bits).

  c4lc predefines `__c4_int32__`, and C4IX's `stdint.h` makes `int32_t`
  `__c4_int32` when it is defined. c4fc has no such type and keeps `int`.

Not changed here, but since (14.23): c4's `long` at 64 bits was its `int`,
so against `unsigned` it gave `unsigned`. Neither KEM writes that.

Tests (test-c4lc): `c4lc_i32.c` (wraparound, `++`/`--`, compound
assignment, globals, members and pointers; conversions from wider values,
arguments and returns; a `uint32_t` array read through an `int32_t *`;
narrow and unsigned operands; sntrup761's `smaller_mask` and `minmax`; a
folded constant) and `c4lc_cnum.c` (the literals), against gcc
-fwrapv's goldens (`c4lc-i32.txt`, `c4lc-cnum.txt`, the same at both
sizes), plain, `-O` and `-minline`, on c4m and c4m32. And Dropbear's dbkat
(test-dropbear), whose sntrup761 and ML-KEM-768 keys, ciphertexts and
secrets, and a changed ciphertext's rejection, are gcc's at 32 and 64
bits.

### 14.20 C's escapes without `-conforming` (2026-12-14 and 17)

C4IX's `cc` never passes `-conforming`, and without it the escapes were
c4cc's: `\t` was 8, `\r` 10, `\a \b \f \v` the letters, and `\xHH` and
`\NNN` did not decode. Nothing said so. Each had been worked around where
it showed:
- `"\033[48;5;"` was a NUL byte and then `33[48;5;`: raycast, built on C4IX
  itself, sent `145m 102m ...` for its colours (c4pc 16702fff wrote 27);
- httpd's `\r\n\r\n` never matched a request's end (docs/c4pc-network.md,
  "CR");
- musl's regex table in libc (`\r \f \a \e`), Wolfenstein 3D's line-input
  cursor (`"\x80"`), the tabs of `/proc/cpuinfo` (backspaces) and Grin's
  reading of CR LF files had the bug unnoticed.

Octal and hex became C's in c4lc and c4fc on 2026-12-14, and the one-letter
escapes on 2026-12-17, in c4cc too, so that the differential battery still
compares like with like. All three now have one table, whatever the flags:
`\n \t \r \a \b \f \v`; one to three octal digits (`"\0012"` is 1 and then
`'2'`, `"\08"` a NUL and then `'8'`); hex to the first byte that is not a
hex digit, with `\X` taken as `\x`; anything else is itself. c4cc.c writes
its own table in numbers, since it compiles itself.

Nothing in the tree depended on the old meaning: each `\t` and `\r`
outside comments in the sources built without the flag means C's. c4.c and
c4m.c, which run C source directly, still know only `\n`, as the original
c4 does.

Tests: `c4lc_esc.c` and `c4lc_octhex.c` (test-c4lc), gcc's answers from
c4cc, and from c4lc with and without `-conforming`, plain and `-O`,
interpreted and compiled at 64 bits and from `c4sc-host32`; both files are
in the lexer sweeps of test-c4sc-lex and test-c4fc, so all the lexers agree
on them. test-ssh builds a line of C with the escapes by C4IX's own `cc`,
and regextest has the regex macros.

### 14.21 A function called by its name in parentheses (E4, 2026-12-14)

ncurses's test programs write `sprintf` as `_nc_SPRINTF`, which
`test.priv.h` defines as `NCURSES_VOID (sprintf)`: the call is
`(void) (sprintf) (temp, "%.*s%d", 8, key, mod)`. c4lc took `(sprintf)` as
any expression and called it as M7b calls through one (`calle`, JMPA),
with its arguments as written. A variadic called by name has its extra
arguments bundled through `__c4cc_make_va` into its last slot; called this
way they were not, and sprintf read 8 as the key's address
(demo_terminfo -x: a page fault at address 1).

Now a name in parentheses followed by `(` is the call by name
(`p:climb`): `(f)(x)` is `f(x)`, for a function and for a variable that
holds a pointer to one, as C says. A call through any other expression is
as it was: c4lc keeps no signature for a pointer to a function without
float or double, so a variadic called through a pointer still gets its
arguments unbundled (`int (*fp)(char *, const char *, ...) = sprintf;
fp(...)`); nothing in the tree does that.

Tests: libctest's `(snprintf)` line (test-libjs holds its output to
`libctest.txt`), and test-ncurses's demo_terminfo `-x`.

### 14.22 Preprocessing numbers (2026-12-17)

BearSSL's `test_speed.c` names its tests `STU(3des_tab_cbcenc)`, with `STU(x)`
`{ test_speed_ ## x, #x }`. c4lc read the argument as the number 3 and the
name `des_tab_cbcenc`, so `##` pasted the 3 alone. C's preprocessor has no
numbers, only *preprocessing numbers* (6.4.8): a digit, or `.` and a digit,
then every letter, digit, `_` and `.`, and a sign after `e E p P`, all one
token whether or not it is a number.

In preprocessor mode the lexer now goes on to that end when a letter, digit,
`_` or `.` touches a number it has read, and makes the whole spelling a
`PpNum` (`lex:ppnum`). So `##` and `#` take it whole, and a macro's name
inside it (`des` in `3des`) is not looked for. A real number keeps its own
kind and value: no token changes but in such a spelling. One left after
preprocessing is an error that says where, as in gcc, and so is one in an
`#if`:

    c4lc: preprocessor: FILE:19: not a number: 3des_tab

(it was two tokens, and whatever the parser made of them; `08` was the two
numbers 0 and 8). One difference from C is kept: `0xe+1` is a single
preprocessing number by C's rule, and gcc's error; here it is still
`0xe + 1`.

c4fc does the same (lex.f `T-PPNUM`, pp.f `RECLASSIFY`). It has no floats, so
`1.5` is a `PpNum` there, which `#` spells right and the compiler refuses.

BearSSL's patch 0001, which left 3DES's timings out for this, is gone. It was
the only source c4lc builds here with such a spelling (a scan of the tree's
9,924 C files), so nothing else compiles differently.

Tests: `c4lc_ppnum.c` against gcc's golden at both sizes (test-c4lc), its
tokens from c4fc's preprocessor the same as c4lc's (test-c4fc), and the two
errors' places in both (`c4lc-where.sh`).

### 14.23 `long` against `unsigned` at 64 bits (2026-12-17)

At 64 bits c4's `int` is the word, and so `long` and `long long` were
`int`. Nothing could tell them apart but C's usual arithmetic conversions:
an `int` and an `unsigned int` meet in `unsigned int`, and a 64-bit `long`
and an `unsigned int` in `long`. c4lc gave both the first answer, so
`-5L * 2u` was 4294967286. It said so here and in M4's test, and then
BearSSL's `i31_moddiv.c` did it for real: `qa -= qa * (r & 2)`, `qa` an
`int64_t` and `r` a `uint32_t`, cut a negative product to its low 32 bits,
and every RSA key made with i31 at 64 bits was wrong. BearSSL was patched
(0004); the patch is gone now.

`long` and `long long` on a 64-bit target are a type of their own, 896:
`p:LL` / `g:LL`, the code `long long` has in two words at 32 bits, which no
64-bit compile ever used. It is one word, loaded, stored, converted and
computed with as an `int` is; `g:ll?`, the two-word kind, is never true at
64 bits. What differs is the conversions:

- **The ranks** are `int < unsigned < long < unsigned long`. Two operands
  that meet in a `long` (`g:longbin?`) take the plain signed operations: an
  `unsigned`'s value is in [0, 2^32) already, so it IS the `long` C makes
  of it, and nothing is masked. `?:`, `~`, unary `-` and `<<` `>>` keep a
  `long`, and a pointer difference is one (C's `ptrdiff_t`).
- **An `int` is still C's `int`** here: `(int)l * u` is unsigned, and
  `i * u` too.
- **Literals:** one with an `L` is a `long` (a `NumL` token), and so is one
  that 32 bits cannot hold. Without `-conforming` an unsuffixed literal from
  2^31 to 2^32-1 stays an `int`, as 14.3 has hex ones; with it a decimal one
  is a `long` and a hex one `unsigned`, as C says.
- **Symbol records** write a `long` as `int`'s code, as they always have
  (`g:recty`), so nothing that reads a `.c4r` sees a difference.

c4fc has the same type (`t_long`, types.f) and writes the same images.

`sizeof` and calls through function pointers were left as `int`s here;
14.25 is what became of them.

What it changed: the 32- and 64-bit disks and the CD were built with every
unit compiled by the compiler before and after and compared. All 3,410 at 32
bits are the same bytes, and all but three of the 1,266 at 64, which only lose
masks: libc's `tremem.c` (an alignment, the same value), Dropbear's
`svr-auth.c` (a failed login's delay, positive either way) and OpenSSH's
`fmt_scaled.c`, whose `scan_scaled` had cut a number of 2^32 or more to its
low 32 bits (nothing here calls it).

Tests: `c4lc_long.c`, gcc -m32's and -m64's goldens (50 of its lines were
wrong at 64 bits), in test-c4lc plain, `-O` and `-minline`, and in
`C4FC_GEN_SWEEP`; BearSSL's own RSA tests with `i31_moddiv.c` as upstream
has it.

### 14.24 Two wide values lost at 32 bits without a word (2026-12-17)

Both since `long long` was made 64 bits on a 32-bit target (M8, 2026-10-20),
both found by glib's tests.

- **A long long constant expression in a static initializer** kept its low word
  only: `{ (0x7137449123ef65cdULL), 1ULL << 40 }`. A literal by itself was
  right; in parentheses, as glib's `G_GUINT64_CONSTANT` writes every one, it
  lost its high word, and glib's SHA-384 and SHA-512 were wrong. Now
  `p:initconst` gives both words. One that initializes an `int` is its low
  word, as in C (`g:llinit`), and one that initializes a `double` or a `float`
  is its value, unsigned or not (`g:fpwide`): `(0xFFFFFFFFFFFFFFFFULL)` was
  -1.0, `(5LL << 33)` 0.0, and the most negative `int` never finished.
  (Still c4's own: an unsigned constant that fills the target's word, with no
  `LL` at 32 bits, `double d = 0xFFFFFFFF;`, is taken for the signed -1.)
- **A variadic with a `double` or a `long long` before its `...`**, called
  through its prototype: the fixed parameters were counted, not their words
  (`g:pwords` read a prototype's types as (type, name) pairs), so the arguments
  after them were gathered one word out. `g:twords` counts them. The same count
  was behind "argument count mismatch" warnings that were not so.

Tests: `c4lc_edgaps.c`, and `c4lc_vwide_a.c` with `_b.c`, gcc's goldens.

### 14.25 What `sizeof` is, and what a call through a function pointer gives (2026-12-17)

Both were an `int`, whatever C says, and lost bits with no word of it.

**`sizeof`** is a type of its own on a 64-bit target, 960: `p:SIZE` /
`g:SIZE` (c4fc's `t_size`), the code `unsigned long long` has in two words
at 32 bits. On a 32-bit target it is still an `int`.

- Against an `unsigned int` it is C's `size_t`: the two meet in `unsigned
  long`. `sizeof x * u` keeps its 64 bits, and `u - sizeof x > MAX` is true
  when `u` is the smaller, as it was when the result was 32 bits.
- Against an `int` or a `long` it stays signed. That is c4's own and not
  C's: `n < sizeof x` is true for a negative `n`, where gcc makes the `n`
  huge. c4's code is written for it -- C4IX's `size_t` is an `int` -- and an
  unsigned order costs two XORs a compare, an unsigned division a call.
- `+ - * / % & | ^ << >> ~ -` and `?:` keep it, so `(sizeof x + i) * u` is
  right too.
- A size the compiler knows and that is not negative -- `sizeof x`,
  `sizeof a / sizeof a[0]`, `sizeof x - 1` -- divides and orders against an
  `unsigned` with the plain opcodes (`g:sizeuns?`, `g:sizeval`): both are in
  [0, 2^63).

**A call through a function pointer** has the type the pointer's declaration
gives. A pointer to a function that returns anything but an `int`, a `char`
or `void` has a type of its own (`p:newfnty`, as one with a float in its
signature has had since 14.13; c4fc's `FN-TYPE`). What that puts right, at
both sizes unless it says otherwise:

- a `long` against an `unsigned` (64 bits), and an `unsigned` result's
  division, order and `>>`, which were signed;
- a pointer: `pf(1) + 2` steps by elements, where it added 2 bytes, and
  `*pf(1)`, `pf(1)[2]` and `sf(1)->m` compile, which were refused;
- a struct that comes back, through the caller's temporary as a direct call's
  does (c4lc only; to c4fc such a pointer is an `int`);
- `F *p`, F a function typedef: the same type as `T (*p)(params)` gives, its
  parameter list read again (`p:fntdty`). It was an `int`, so a double went
  in and came back as a word;
- `(*f)(x)` and `(&f)(x)`, f a function, are the call `f(x)` (`g:calltgt`).
  `(*f)(x)` with an f that returns a pointer jumped to f's first code word,
  and a variadic one's extra arguments went unbundled. `(k ? f : g)(x)` has
  the type of what it calls.

Two pointers of one signature are one type, so their difference counts
elements. A symbol record writes such a pointer as an `int`, as it did
before 14.13 (`g:recty`): the code is an index into this unit's own table.
A `char`'s result is an `int` still, which is what it promotes to.

**An `int` parameter of an inlined function** is an `int` to the body
whatever the argument is: since 14.23 a `long` argument substituted for it
made the body's `x * u` a `long`. `t:cwrap` drops a literal's type, and casts
anything else that is not plainly an `int`, which generates nothing. Only
c4lc's `-minline` at 64 bits had this; c4fc gives a splice slots of their own.

What it changed: every compile the 32- and 64-bit disks and the CD take, by
the compiler before and after. Of 3,480 at 32 bits one differs (Simon
Tatham's midend.c, whose `bool` through a pointer is no longer made 0 or 1
twice), and of the 1,266 at 64 bits about sixty, in BearSSL, Dropbear,
ncurses, Busybox and libc's regex. Each is shorter by a few masks (`PSH; IMM
0xFFFFFFFF; AND`) that a product with a `sizeof`, or an `unsigned` from a
function pointer, no longer needs; nothing is longer.

Tests: `c4lc_size.c` (40 of 73 lines were wrong at 64 bits and 9 at 32, and
five more did not compile) and `c4lc_fnret.c`, gcc -m32's and -m64's goldens,
in test-c4lc plain, `-O` and `-minline`; the first in `C4FC_GEN_SWEEP` too.

### 14.26 What glib needed (E6, 2026-12-17)

- **`constructor` and `destructor` are names** outside an `__attribute__`:
  glib's `gthread.h` has `GPrivate* (*private_new) (GDestroyNotify
  destructor);`. They were keywords everywhere. `p:untag`, which drops the
  attributes c4 has no use for, gives the two their names back unless they
  stand just after an `__attribute__((`.
- **`sizeof (T[N])` in a constant**, of any number of dimensions: gvariant.c's
  `G_STATIC_ASSERT (sizeof (GVariantBuilder) == sizeof (guintptr[16]));`.
  In an expression it was there already (14.18).
- **`sizeof` of `i++`, `--p` and the like in a constant**: `g_clear_pointer
  (i++, g_free)` asserts `sizeof *(i++) == sizeof (gpointer)`.
- **Universal character names** in strings, `\uXXXX` and `\UXXXXXXXX`, under
  `-conforming`: the character's UTF-8, as gcc writes it.

`src/tests/c4lc_edgaps.c` has each, its golden gcc's. (The wide constants and the variadics that glib's
tests found are 14.24.)

### 14.27 An `unsigned int` made an `int` at 64 bits (2026-12-20)

At 64 bits `int` is the word and `unsigned int` keeps its values in
[0, 2^32) (14.1). Converting one to the other emitted nothing, so the
`int` held the unsigned value: `(int)4294967295u` was 4294967295, where
every C with a 32-bit `int` gives -1. Nothing made of an unsigned could be
below 0 as an `int`: not `-u`, not the difference of two unsigneds stored
in an `int` or returned as one. Busybox's `isqrt` loops until
`(int)shift >= 0` fails, so it looped forever, and `diff` hung on it; diff's
`c[j] = -serial` and `line_compar`'s `return l0->serial - l1->serial` were
wrong too (Busybox patches 0023 and 0024, now gone).

**The rule:** at 64 bits an `unsigned int` made an `int` takes its sign
from bit 31 -- the value C's 32-bit `int` would read from the same bits --
by a sign-extension from bit 31 (`g:u2i?`, `g:sext! 32`). It is applied
wherever a conversion to `int` is made:

- a cast (`g:convert!`), and a cast in a constant (`p:convval/f`, from
  `p:constcast` and `p:cfcast`): `case (int)0xFFFFFFFFu:` is `case -1:`;
- an assignment, a compound assignment, a return and a bit-field store
  (`g:sconv!`);
- a local's initializer (`g:eminit/0`, which converts nothing else: the
  narrow types are cut by their loads);
- an argument for a parameter declared `int` (`g:pusharg`): the callee
  sees what the assignment would have given it. Variadic arguments and
  calls without a prototype are passed as they are, as before.
- an inlined call (`-minline`): the tree pass casts an argument for an
  `int` parameter to `int` at both sizes now (`t:cwrap`), as it did at 64
  bits for a `long` (14.25). At 32 bits the cast generates nothing, but an
  `unsigned` spliced into `int v` had kept its type there, so `v < 0`
  compared unsigned (`neg(x - y)` was 0: wrong with the old compiler too).
  c4fc's inliner, which stores each argument in a slot, converts it there
  (`INL-ARGS`).

**What it does to C4's own programs:** they get the 32-bit machine's
answers. There `int` and `unsigned` are one word, so `(int)u`, `int i = u`
and `f(u)` for `f(int)` already read bit 31 as the sign, and everything on
the 64-bit disk is built for the 32-bit one too. libc says so already:
`INT_MAX` is 2^31-1 at both sizes. That holds where libc writes `int` for
C's `size_t` (`size_t` itself, unless `__C4IX_UNSIGNED_SIZE_T`, and
`memcpy`, `malloc` and `snprintf`'s lengths): an `unsigned` of 2^31 or more
passed there is negative at 64 bits now, as it always was at 32.

**Why not a 32-bit `int`** (the other way to C's answers): `int` is the
word in every program, image, libc and kernel c4 has, its loads, stores,
pointer arithmetic and symbol records. A 32-bit `int` would change all of
them, at 64 bits only, for the sake of the one conversion that was wrong.
The rule here touches nothing but that conversion: an `int` made from an
`int`, a `long`, a pointer, a `size_t` or an `unsigned long` is the word
it was, and so is a literal (14.3: an unsuffixed literal up to 2^32-1 is an
`int` at 64 bits, as before). The other direction already gave C's
answers: an `int` made `unsigned` is cut to 32 bits, and `int` against
`unsigned` meet in `unsigned`.

Not done: a global's initializer is not converted (it never was, for any
type), so `int g = 4294967295u;` at file scope is still 4294967295; a
cast, `int g = (int)4294967295u;`, is -1.

c4fc does the same (`U2I?`, gen.f's `CONVERT,`, `SCONV,`, `PUSH-ARG` and
the local initializer; parse.f's constant cast) and writes the same bytes.

What it changed: every unit of the 64-bit disk, the images and the CD
compiled by the compiler before and after (1,814 at 64 bits; nothing at 32
can change but under `-minline`, which no build uses). 400 units differ, each
by the sign-extensions added. A compiler that names the line of each one
showed what they are: Busybox, glib, vim, mc, PCRE2, ncurses, BearSSL,
Dropbear and OpenSSH, ported C that is now given C's answers; and in C4's
own code (libc, libc4ix, tls, sntp, winkit) and the float helpers c4lc
splices in, conversions of values below 2^31 -- exponents, lengths, flags --
which do not change. One idiom did: libc's `net.c` and `netdb.c` kept a
host-order address positive in a word with `ntohl(x) & ALL32`, an
`unsigned` then made an `int`. They write `(int)ntohl(x) & ALL32` now, the
same value as before at both sizes. sntp's `s = (int)osec` was negative
after 2038 at 64 bits then, as at 32; it is a `long` since 2026-12-23
(c4ix-files.md, F2). Busybox's `0014` went that day too.

Tests: `src/tests/c4lc_uint.c`, gcc's golden (the same at 32 and 64 bits),
in test-c4lc-uint by the Lisp c4lc at 64 bits and lc64 and lc32, plain,
`-O` and `-minline`; in `C4FC_GEN_SWEEP` and `C4SC_BACK_DIFF`. The old
c4lc got 14 of its 47 lines wrong at 64 bits, and 2 at 32 under `-minline`.

### 14.28 Variable-length arrays and wide strings (2026-12-21)

Autoconf's C99 test, which a configure script runs to choose its compiler
(pcre2's insists on C99), had two things c4lc refused: a variable-length
array, `int dynamic_array[ni.number];`, and a wide string, `.name =
L"Test wide string"`. Everything else it asks of C99 (`_Bool`, `restrict`,
variadic macros, flexible array members, designated initializers, `long
long`, `for (int i ...)`, declarations after statements) c4lc already had.
With both, C4IX's `c99` defines `__STDC_VERSION__` as 199901L (C11's
`_Alignas` and `_Alignof` are still missing).

**Wide strings.** `L"..."` is a token of its own, WStr (`c4lc-lex.lisp`),
holding its bytes as a Str does; to the parser it is `(wstr S)`, and a
string joined to one is wide too (`p:strlit`). Its type is `int *`, an
array of `wchar_t`, which is `int` (libc's `wchar.c`: the C locale, a
character a byte). Each byte is one `wchar_t`, so the data holds a word a
byte and a 0 word (`g:dwstr`, aligned). It may stand where a string may:
an expression, `sizeof` (its words), a pointer's initializer, global or
local or in a struct, and an array of `wchar_t` (`wchar_t w[] = L"..."`,
sized from it as `char c[] = "..."` is). gcc reads a source's UTF-8 as
characters and an `\x` escape up to the width of `wchar_t`; c4lc gives a
byte each, as `L'x'` already did, so only ASCII and escapes below 256 are
the same.

**VLAs.** A local's first array size that is no constant, `T a[E];`, makes
a VLA (`p:vlasize?` decides from the tokens up to the `]`: a name that is
no constant, no type name and no member after `.` or `->` makes it one;
`sizeof`'s operand is skipped). A size that is a constant parses as it
always did, so a program without a VLA compiles to the bytes it did. The
parser makes it two locals (`p:vladecl`):

- `vla.n.K`, an `int`, `E * sizeof(T)` -- worked out once, when the
  declaration runs; `sizeof a` reads it (`p:sizeofname`), and keeps the
  declaration's size whatever happens to `E` after;
- `a`, a pointer to the first element, set from
  `__builtin_vla(vla.n.K, vla.m.K)`; `a[i]` indexes it, it decays as an
  array would, and `&a` is its value (C's `&a` is that address).

and a third, `vla.m.K`, the declaration's **mark**, among the function's
first locals with an initializer of 0. A function with one is never
inlined (attribute 128, as a compound literal's). Only the first size may
vary: `int g[n][3]` is a VLA of rows; `int g[3][n]` is an error, as is an
initializer.

`__builtin_vla` is `__builtin_alloca` (busybox-port.md 9): the same frame
words S and T, the same code ahead of the statement, and its words are the
frame's. What it adds is giving them back. C frees a VLA when its block
ends, and when a jump goes back over its declaration; alloca keeps its
words to the return, so a loop that declared a VLA would take more stack
each time round. So (`g:vlamark`, `g:vlaend`):

- **When the declaration runs**, its mark, if set, says where S was before
  it last ran: S and sp go back there (`g:vlaback`), giving back what it
  and everything after it took. If not set, it is set to S. Then the marks
  of the VLAs declared after it in its block, nested blocks too, are
  zeroed: what they marked has just been given back, or is about to be
  taken again (`g:vlarest`, from `g:stmts`, `g:declstmts` and
  `g:localinits`). Then its words are taken.
- **When its block ends**, S and sp go back to the highest set mark of the
  block's VLAs, nested ones too, the one taken first; all of them are
  zeroed.
- **A block left by break, continue or goto** keeps its words until its
  declaration runs again (the next time round) or an enclosing block ends;
  the return gives back the rest. So a loop takes no more each time round
  however it is left, and nothing in scope is given back: a VLA declared
  before a mark in an enclosing block was there first, and one declared
  again since the mark was set has zeroed it.

Marks are addresses in one frame, compared as unsigned (each with its top
bit flipped), so an unset one, 0, is the least.

**setjmp.** A longjmp comes back with sp as the setjmp left it, and S, a
frame word, as the code since left it -- lower, if anything was allocated
after the setjmp. An allocation after that would take words below S that
sp has given back. So in a function with alloca's or a VLA's words, `if
(setjmp(b))` (setjmp is only ever a whole condition, C4IX's setjmp.h, and
libc's is `__c4ix_setjmp`) keeps S in a temporary before the call and puts
it back first thing in each branch (`g:sjcall?`, `g:ifstmt`). Marks set
since stay set, and are given back to when their declarations run again:
below S, that only takes words, never gives back any in use.

What it changed: every unit of the 64-bit disk, the images and the CD,
compiled by the compiler before and after at both sizes: 5,791 units
(3,943 at 32 bits, 1,848 at 64), all the same bytes. Nothing there
declares a VLA or writes `L"..."`, and no function has alloca's words and
an `if (setjmp(...))` both. The first run found the size scan taking
OpenTyrian's `int wMenuItem[COUNTOF(gameplay_name) - 1] = { 0 };` for a
VLA: COUNTOF's `sizeof *(x)` was not skipped whole. `p:vlaskip` skips
sizeof's operand now, prefix operators, a name or a parenthesized
expression, and what follows it.

**c4fc** has the wide strings (lex.f's WStr, `n_wstr`, emit.f's `D-WSTR,`
and `ID-WSTR,`, the initializers' kind 8) and writes c4lc's bytes for them.
It has no VLAs, and refuses one by name (parse.f's `VLA-AT?`): c4fc takes
C89's declarations, at the top of a block, with no `for (int ...)` and no
typedef, so the C99 programs a configure script tries were never its to
compile, and `c99` is c4lc.

Tests: `src/tests/c4lc_vla.c` and `c4lc_wstr.c`, gcc's golden (the same at
32 and 64 bits, counts rather than bytes), in test-c4lc-vla by the Lisp
c4lc and lc64 and lc32, plain, `-O` and `-minline`, and in
`C4SC_BACK_DIFF`. c4lc_vla.c: sizes, `sizeof` after the size has changed,
a struct member as the size (the C99 test's way), rows, recursion, 4,000
rounds of a thousand-word VLA, continue, break and goto back over one, an
outer VLA's values kept while inner ones come and go, and wide strings.
c4lc_wstr.c, the wide strings in every place above in C89's form: c4fc
too, plain, `-O` and `-minline`, and in `C4FC_GEN_SWEEP`. test-c4lc-vla
also has c4fc refuse a VLA. test-c4ix-c99 has a VLA declared after a
setjmp that 2,000 longjmps come back over, and `__STDC_VERSION__`, run by
`c99` on C4IX against gcc.

### 14.29 Faster compiles: headers read once, small integers, a macro table (2026-12-23)

`./configure` on C4IX was 91% compiling (helios
`~/gate/plans/compiler-speed-investigation.md`): a run of pcre2's that
answered its checks from `config.cache` cost 9% of the first. A check
with autoconf's usual includes cost 3,019 M instructions in C4IX, 82% of
them preprocessing. Every C4IX header is a stub that includes `libc.h`
(36 KB), and the preprocessor lexed each `#include` in full: 21 includes
read libc.h about ten times. Profiled natively (`c4sc-host32` under
callgrind), three things made the cost:

- **A header read once is not lexed again** (`pp:include`, c4lc-pp.lisp).
  When a file's tokens are all one `#ifndef G` ... `#endif`, with nothing
  after it but the rest of the `#endif`'s line and no `#else` or `#elif` of
  its own, its text and G go in `pp:guards`. A later `#include` that reads
  the same text while G is defined would give nothing, and is skipped:
  GCC's multiple-include optimisation. It's keyed by the text, not the path,
  so `sys/../libc.h` is `libc.h`, and no link can fool it. The file is
  still read and numbered (`lex:fileno`) as `lex:file` did, so messages and
  `-g`'s file table are as they were.
- **Small integers are made once** (`gc_ints`, c4sp's gc.h and cells.h).
  Every integer was a heap cell, and integers were 57% of the cells a
  compile made, mostly the lexer's positions and characters. -16 to 4095
  are now 4,112 cells made by `gc_init`, outside the arena, so the collector
  never marks or sweeps them. `mk_int` hands out the one cell for a value,
  and nothing writes into an integer cell once made.
- **The macros are a table** (`table:`, c4sp-design 7). `pp:find` searched
  a list name by name, and `pp:define!` rebuilt the whole list to undefine
  first, about a third of a compile between them. `pp:macros` is now a
  hashed table.

The compiler's output is unchanged: 4,772 units of the 64-bit disk, the
images and the CD, each compiled by the new compiler and the old one
(2,919 at 32 bits, 1,853 at 64), came out byte for byte the same, as did
the probe files with and without `-g -O` at both sizes. c4fc needs no
change: its bytes are still c4lc's (`C4FC_GEN_SWEEP`).

| | before | after |
|---|---:|---:|
| the check, natively (x86 instructions) | 1,071 M | 249 M |
| the check in C4IX (`c99 -c`) | 3,019 M | 728 M |
| preprocessing it (`c99 -E`) | 2,482 M | 269 M |
| the check with configure's `-g -O2` | 3,668 M | 1,255 M |
| pcre2's whole configure in C4IX | 110 G | 52 G |
| ... its wall time (c4pc-host on helios) | 545 s | 308 s |

With `-g -O2`, c4sc's optimiser (`-O`) and the source map are now about
40% of a check. They're also the package's build flags, so configure keeps
them.

### 14.30 What NetSurf needed (2026-12-23)

NetSurf is C4IX's browser (docs/c4ix-tls.md). The compile probe (helios
`~/gate/netsurf/ns1.sh`, plan-netsurf) compiles each of its C files on
its own. Five of the failures were c4lc's. `src/tests/c4lc_nsgaps.c` has
each one, with gcc's answers (`make test-c4lc-nsgaps`).

**A chain of designators**, `.p.property = X` (NetSurf's
`utils/idna_props.h`), `[2].x = X`, `.v[1] = X`. The parser reads it as
the first designator's subobject braced, `.p = { .property = X }`
(`p:desigrest`), so the generator gets nothing new. C sets only the
member a chain names. So two chains that follow one another into the same
subobject, `.lo.x = 1, .lo.y = 2`, merge into one brace (`p:dmerge`). A
braced `.lo = { ... }` still starts `lo` again, as C has it. C puts a
value with no designator after a chain, `.a.x = 1, 2`, in the chain's
innermost subobject, after the member the chain named, and on past that
subobject's end. The parser knows no layout and can't say where that is,
so it refuses the value by name instead of putting it in the wrong place.

**A VLA whose inner size varies**, `int widths[bw->cols][bw->rows]`
(`desktop/frames.c`). Only the first size could vary before (14.28). Now
a local `T a[E1][E2]` whose `E2` is no constant (`p:vla2decl`) is a VLA of
`E1 * E2` T's. Its row length `E2` goes in a fourth local, `vla.r.K`,
worked out before the rest. `a[i]` is row i's address, `a + i * vla.r.K`,
a pointer to T (`p:vlaindex`), so `a[i][j]` indexes that pointer.
`sizeof a` is the whole array (`vla.n.K`), and `sizeof a[i]` is `vla.r.K`
T's (`p:vlarowsize`). Only two dimensions: a third would need a row of
rows, and is an error by name.

**A parameter of function type**, `void (ellipsefn)(nsfb_t *, ...)`
(libnsfb's `plot/generic.c`) or `int g(int)`, is a pointer to the
function, as C 6.7.6.3 says. The parser reads it as `T (*name)(...)` would
be (`p:fnparam?`).

**An attribute after a function's declarator**, `static void
f(void) __attribute__((constructor));` (libnsfb's `NSFB_SURFACE_DEF`
registers each surface so). It is read where a prototype's `;` or a
definition's `{` would be (`p:tailattrs`). The constructor or destructor
of a prototype is its definition's too (`p:ctorfns`, as `p:staticfns`
carries `static`).

**Data past 256 KB.** c4lc-gen built the data segment in a 256 KB buffer
(`g:DMAX`). libutf8proc's tables are 300 KB. Now the buffer starts at
256 KB and doubles when a write would pass its end (`g:dneed`), up to
64 MB, past which "data segment full" still stops the compile.

**`__func__` in a static local's initializer** (2026-12-24). libnslog's
`NSLOG` writes `static nslog_entry_context_t _nslog_ctx = { ...,
__PRETTY_FUNCTION__, sizeof(__PRETTY_FUNCTION__) - 1, ... }` in every
function that logs. In an expression, `__func__`, `__FUNCTION__` and
`__PRETTY_FUNCTION__` were already the function's name (`p:idexpr`). In a
global's or a static local's initializer, the name alone was read as a
function or global it must name. It is the name, a string, there too
(`p:init`). A program without one compiles as it did: a bare
`__PRETTY_FUNCTION__` in an initializer was an error before.

**A parameter of a char array typedef's type**, `void f(const symbol_t
s)` with `typedef char symbol_t[8]` (libcss's list markers, which drew
garbage for `1.`), is a pointer to char, as `char s[8]` is. The parser made
it a pointer to the whole row: `p:arraysize/t` keeps a row's element in
`p:rowelem` for `p:elemty`, which took it for none when it was false, and
char is type 0. It tests for nil now, in K&R parameters and locals too
(test-netsurf found it; c4lc_nsgaps.c's `charrows`).

A program that uses none of these compiles to the bytes it did. The old
compiler and the new one each compiled the tree's C files that compile
alone (143, at both sizes, with and without `-O`) and 595 of NetSurf's
(32 bits, `-O`), 1,167 compiles in all. Every output was the same byte
for byte, and the new compiler refused nothing the old one took (helios
`~/gate/netsurf/cmp.sh`). c4fc has none of the five: NetSurf is built by
c4lc.

### 14.31 Cheaper `-g` and `-O`: a native CRC, helpers only where used (2026-12-24)

After 14.29, configure's `-g -O2` cost a check 1,255 M instructions in C4IX
against 728 M without. Profiled natively (`c4sc-host` under callgrind, the
check with autoconf's usual includes: 250 M plain, 339 M `-g`, 372 M
`-O`, 489 M both), two things made most of it, and a third weighed on
every compile:

- **The source map's checksums** (`-g`). `-g`'s file table gives each
  file's CRC-32 (section 15), and `lex:crc` summed it in Lisp, a bit at a
  time over a table: 70 M for libc.h and its stubs. It's now a builtin,
  `string:crc32` (c4sp-design 7), with the same sums.
- **The tree passes over the spliced helpers** (`-O`). C4IX's headers say
  `double` and `long long`, so every unit that included them had
  softfp.c's 95 helpers spliced in (`p:withfp`), and at 32 bits the long
  long ones (`p:withll`). The generator compiles only the helpers a unit
  calls, but the tree passes walked them all, 120 M of a check (funtable,
  folddecls, vcollect, close). Spliced helpers (`t:spliced?`, c4lc-tree)
  are now skipped by `t:vcollect` and `t:funtable`.
- **The splice itself**. Lexing, parsing and keeping the helpers cost even
  a plain compile about half of it: without them the check is 120 M, not
  250 M. So a unit whose own files don't say float or long long is now
  parsed without them (`parse:lean`, c4lc-parse `p:withhelpers`). "Its
  own" is any file not included with `<...>`, or by a file that was (the
  preprocessor keeps them in `lex:sysfiles`). Busybox's units are a
  wrapper `.c` that includes the real one with `"..."`. The helpers' files
  are still numbered (`p:helperbase`), so later file numbers and `-g`'s
  table are as they were.

A lean unit may still want a helper: a call of `atof`, or a `double` it
got from a header's macro. The generator then sets `gen:needhelp`, emits no
call for it (`g:fpcall`) and goes on, so that the pass ends. The drivers
(c4lc.lisp, and c4sc's `body.h` for c4sc-host and c4sc.c4r) then throw the
module away and compile the unit again from its tokens, as before:
`parse:lean` false, parser, tree passes and generator freshly loaded (or
`sc_init_*`'d) with their switches set again. Lean is off under `-mfpu`,
where float code calls no helper at 32 bits, and in the tools that only
parse (c4lc-ast, c4lc-eq), which have no generator to ask.

A unit compiled lean is what the splice made, except for one thing:
softfp's `__c4fp_hw` has two static locals, `asked` and `has`, that every
unit carried whether or not it called it. A unit with no float code now has
neither: two words less BSS and two symbols fewer, so the later symbols are
renumbered. Units with float code are unchanged, byte for byte (the user's
choice, 2026-12-23).

Checked on 5,766 units of the 64-bit disk, the images and the CD, each
compiled by the new compiler and the old one (3,936 at 32 bits, 1,830 at 64),
and again with `-g` and `-O` taken out. A structural compare
(helios `~/gate/configure/op/objcmp2.py`) found every pair the same, or
different only by those two statics. With the flags as built, 4,147 were
identical and 1,619 differed only so. Without the flags, 4,243 were
identical, 1,509 differed only so, and 14 were refused by both compilers
alike: dropbear's mlkem768.c needs `-O` to drop an unused
`__builtin_popcount`, and temporaries the build had removed. After merging
c4pc 564abba5, all 11,532 compiles again (as built and without the flags,
by both compilers built afresh): 8,382 identical, 3,128 only the statics,
22 refused by both for the same two reasons.

| | before | after |
|---|---:|---:|
| the check, natively | 250 M | 125 M |
| ... with `-g -O` | 489 M | 128 M |
| a unit with float code of its own, `-g -O` | 1,003 M | 844 M |
| a unit compiled twice (`atof` only), plain | 280 M | 320 M |
| the check in C4IX (`c99 -c`) | 728 M | 368 M |
| ... with configure's `-g -O2` | 1,255 M | 379 M |
| pcre2's whole configure in C4IX | 52 G | 42 G |
| ... its wall time (c4pc-host on helios) | 308 s | 275 s |

The unit compiled twice is the cost of the scheme: about 15% more for a
plain compile, still less than before for `-g -O`.

### 14.32 `__STDC__`, `__STDC_VERSION__`, and a call to an undeclared function (2026-12-24)

**The predefines.** c4lc defined neither `__STDC__` nor `__STDC_VERSION__`
(C4IX's `cc` gave both by `-D`, but nothing else did). A header that asks
by them took c4lc for a pre-ANSI compiler: zlib's `zconf.h` defined
`const` away in every file that includes `zlib.h`, and `gzprintf` was a
stub that wrote nothing, until the port gave `-D STDC -D HAVE_VSNPRINTF`
(zlib's `c4/README.md`). Now `pp:builtins` (`c4lc-pp.lisp`) predefines
`__STDC__` as 1 and `__STDC_VERSION__` as `199901L`, what C4IX's `cc`
said: c4lc has what autoconf's C99 test asks for (14.28). c4sc-host is
built from the same Lisp, so says the same. c4fc's `PP-RESET` predefines
both as well, though it refuses a VLA, so that a unit means the same to
both compilers. `-U` takes either away; cc's `-D`s redefine them to the
same and are harmless. `test-c4lc-stdc` holds the Lisp c4lc, lc64, lc32
and c4fc to gcc `-std=c99`'s answers (`src/tests/c4lc_stdc.c`).
`C4FC_GEN_SWEEP` cannot have it: the sweep gives c4lc gcc `-E`'s output,
and gcc's own `__STDC_VERSION__` is C17's.

**What it changed.** The old compiler and the new each compiled every
unit of the 64-bit disk, the 32-bit images and the CD (helios
`~/gate/stdc/wrapp.sh`, run on penguin, then `wrapp2.sh` with disk64 made
afresh: 10,826 compiles; `wrapp3.sh` the PDCurses change below). 239
objects changed, in five places, and each of them is the old one again
when compiled with `-U __STDC__ -U __STDC_VERSION__` (`why.sh`):

| where | units | what `__STDC_VERSION__` switches |
|---|---|---|
| glib (`gmacros.h`) | 78 at each size | `G_STRFUNC` is `__func__`, not `"???"`: `g_return_if_fail` and the assertions name their function. `inline` is no longer `#define`d to `__inline`, which compiles the same |
| mc | 25 at each size | glib's `G_STRFUNC`, through its headers |
| PDCurses (`curses.h`, `curspriv.h`) | 2 at 32 bits, `printw.c` and `scanw.c` | `PDC_99`: `curspriv.h` has them use `vsnprintf` and `vsscanf`. `curses.h` includes `<stdbool.h>` now; PDCurses' own (`games/pdcurses/c4/stdbool.h`, first on its include path and the BSD games') keeps `bool` an `unsigned char`, the byte gcc's `_Bool` is, where C4IX's libc's is an `int`. So `WINDOW`'s layout, the other 45 units and the 73 of the BSD games are the bytes they were, and a game's saved `bool` reads back |
| Shadow Warrior (`game.c`) | 1 at 32 bits | the `-h` help line separates by `\u2014` (an em dash) for `--` |
| zlib | 15 at each size | the port's `-D STDC -D HAVE_VSNPRINTF` gone (`ports/zlib/c4.mk`): the new compiler without them writes the bytes the old one did with them |

No unit failed with one compiler and not the other. test-zlib,
test-c4ix-c99, test-glib, test-sw, test-pdcurses and test-bsdgames give
what they did (the last two stop at their known failures, `check.txt`).

**A call to an undeclared function** is an error in c4lc, not C89's
implicit `int f()`: "undefined identifier: NAME" from every c4lc, and
"a function was called but never defined" from c4fc. Nothing is compiled
with a guessed type, which at 64 bits would cut a 64-bit answer, `lseek`'s
say, to an `int`. A function used before its definition in the same unit
is still found (`g:prepass`). `test-c4lc-stdc` checks the refusal
(`src/tests/c4lc_undecl.c`).

### 14.33 A tested value still in A (2026-12-27)

**The waste.** `return uthr_slot ? (int *)*uthr_slot : 0;` (libc4ix's
`uthr_tb`) worked out `uthr_slot` for the test and then again for the
arm, though BZ leaves A as it was: under `-fpic` that is six
instructions, `IMM off; PSH; IMM __c4_dbase; LI; ADD; LI`, before the
`LI` the arm wanted. The same in `p && p->x`, `if (p) return *p;`,
`s.p ? *s.p : d`, `a[i] ? a[i] : d`, and in the body of `while (p)` and
`for (; p;)`.

**The rule.** After the branch of `?:`, `&&`, `if`, `while` or `for`
falls through, A holds the tested value, so the first read of exactly
that lvalue takes it from A instead of emitting it, provided:
- nothing has been emitted since the branch: no instruction (so no call,
  no store, no `++`), and no label (a loop head, a `case`, a `goto`'s
  target: code can arrive there with something else in A). `-g`'s line
  items do not count, so `-g` changes no byte (§15);
- the tested expression reads a non-volatile object and does nothing
  else: a variable (local, global or extern), `*`, `->`, `.` and `[]` of
  such, a subscript a number or such a variable. Nothing volatile at any
  level of any of it, so a pointer to volatile is read again too (more
  than C asks, and simple);
- its value is a load, not an address: no struct, no array; and no
  `long long` or float, whose test is a call or a comparison, not the
  value;
- its names still mean the same objects: a block may have declared one
  again (`if (p) { static int *p = &q; return *p; }` reads the inner p).

`||` is left alone: after BNZ falls through, the value is 0, and nobody
dereferences it. A volatile is read again, as C asks.

**Where.** c4lc-gen.lisp's `g:rmark` (after `g:texpr`), `g:rarm!` (after
the branch) and `g:rhit?`/`g:rtake` at the top of `g:expr`; `g:nemit`
counts what `g:emit` emits. c4fc does the same (gen.f's `RU-MARK`,
`RU-ARM`, `RU-HOOK` through a hook on its GEN generic, dsl.f's
`HOOKED-GENERIC:`), with `CN` and a label count, `NLAB` (emit.f), bumped
at every branch target, loop head and case, for `g:nemit`: test-c4fc
holds the two to the same bytes, C4IX's kernel and c4th included.

**What it changed.** The old compiler and the new each compiled every
unit of the 64-bit disk, the 32-bit images and the CD (helios
`~/gate/ternreuse/wrap.sh`, `sum.sh`): 6,924 compiles, none failing with
either. 1,554 of the 32-bit objects and 690 of the 64-bit ones changed,
none grew, and they are 165,052 and 152,928 bytes smaller (0.12% and
0.13% of them, `-g`'s maps included; `cmp/changed.tsv` lists each with
its saving). The most: C4IX's `sh` (5,416 bytes at 64 bits), C4KE
(2,776 at 32), `hvweb` and `c4si` (about 2,200 each), the kernel's `vfs`
and `mmu` (2,140 and 1,860). `uthr_tb` is `IMM; PSH; IMM; LI; ADD; LI;
BZ; LI; JMP` under `-fpic` now, and `IMM; LI; BZ; LI; JMP` without.

`test-c4lc` checks `src/tests/c4lc_ternreuse.c`: twenty functions, each
with globals of its own, so that c4rdump's patch listing says how often
each is read (`src/c4sp/tests/ternreuse.sh`): once where the value is
taken from A, and every time where a volatile object, a volatile pointer,
a pointer to volatile, a call, a store, a test with a side effect, a name
declared again or a loop head comes between. Plain, `-O`, `-g` and
`-minline`, with gcc's answers at 64 bits and, by lc32, at 32. It is in
`C4FC_GEN_SWEEP` and `C4SC_BACK_DIFF` too.

### 14.34 `#include_next` (2026-12-27)

gcc's `#include_next <NAME>` is `#include <NAME>` searched for in the `-I`
directories after the one the file it is in was found in. A header uses it
to wrap the one of the same name it hides: bsd-games' `include/stdio.h`,
`stdlib.h`, `string.h`, `signal.h`, `termios.h` and `sys/cdefs.h`,
`sys/poll.h`, `sys/ttydefaults.h` add BSD's extras to the system's, and
gnulib's replacement headers, in many GNU packages, do the same. c4lc
stopped at it ("unknown directive"), so bsd-games' own build could not
compile a unit (plan-bsdbuild B3).

**c4lc** (`c4lc-pp.lisp`): `pp:resolve` leaves in `pp:lastnext` the `-I`
directories after the one a file was found in, `(list DIRS)`, or false
when it was not found through the list (the file compiled, a `"..."`
beside its includer, an absolute name). `pp:include` carries it in the
PPDir marker before the file's tokens, and the includer's in the one
after, as it carries the directory and the name, so `pp:curnext` is the
current file's while its tokens are read. `#include_next` resolves with
ANGLE `'Next`: `pp:curnext`'s directories, or, in a file not found
through the list, the whole list as `<...>` has it, as gcc does (gcc
warns in the main file). Its name may be `"..."` or `<...>`: the search
is the same. The lexer reads `<NAME>` after `#include_next` as one header
name, as after `#include` (`c4lc-lex.lisp`). A name no later directory
has stops the compile: "cannot find include_next: NAME". The guard
optimisation (14.29) is keyed by a header's text, so a wrapper and the
header it wraps are two headers to it.

**c4fc** (`pp.f`) is the same: the index of the `-I` path after a file's
own, per file serial (`FNEXT`, beside `FDIR` and `FNAME`), -1 when not
found through the list; `PP-RESOLVE-NEXT`, and the directive
`include_next`; `lex.f` arms the header-name scan for it.

**The test**: `src/tests/c4lc_inclnext.c` with `-I src/tests/inclnext/a
-I .../b -I .../c`: a wrapper of a guarded header included twice, a
chain of three, a name with a directory that skips a directory without
it, `#include_next` in the file compiled, and the `"..."` form; gcc's
answers (`c4lc-inclnext.txt`) from the Lisp at 64 bits and lc32 at 32
(test-c4lc), c4lc's tokens and image from c4fc (test-c4fc), and
`c4lc_inclnext_miss.c`'s failure.

**What it changed**: nothing compiled before. Every unit of the 32-bit
images and the 64-bit disk was compiled by the old compiler and the new
(helios `~/gate/bsdbuild/pjob3.sh` on penguin, the old c4sc-host and
c4sc-host32 kept from before the change): 6,118 objects, 4,043 at 32 bits
and 2,075 at 64, all the same
bytes, none failing with one and not the other (test-c4lc, test-c4fc,
test-c4ix-c99 and test-c4ix-bsdbuild pass with it).

## 15. Source maps: `-g` (track S, S0-S2, 2026-10-24)

docs/c4-explorer.md §2 is the design. This section records what c4lc does.

**The format** is an extension trailer after the S segment. It is the
word `X`, then chunks. Each chunk is a tag of four letters, a length, and
the payload padded to a word. The trailer ends with a 0 tag. The source
map is the `SMAP` chunk: files with their size and CRC-32, functions, and
rows. Every loader stops at S, so a mapped image runs as it would without
the trailer. `load-c4r.c` reads the map with `C4ROPT_SRCMAP`, `c4rdump
-l` prints it, and `libjs/c4r.js` reads it for the explorer. `c4r.lisp`
decodes and encodes chunks. c4opt keeps a chunk with a lower-case fourth
letter and drops an upper-case one, such as `SMAP`, because code it
rewrites no longer matches the map. c4opt-run carries the map instead
(S2, below). c4rstrip writes no trailer.

**The invariant.** `-g` changes no byte of an image: the `-g` file is the
`-g0` file with the trailer after it. `src/c4sp/tests/srcmap-invariant.sh`
holds 182 pairs to that rule. They are every `src/tests` program c4lc
compiles, plainly, with `-O`, and with `-O -mfuse -minline`, plus C4IX's
kernel modules preprocessed by c4lc. `-g0` is the default until every
compiler makes maps (S6).

**How the lines get there.**
- **Locations.** A token's line is a location: `file × 2^20 + line`.
  File 0 is the file compiled. Only `-g` numbers the other files, so
  without it a location is the line it always was, and every error and
  golden is unchanged. Under `-g`:
  - an error in another file names it, as in `c4lc: errh/b.h:2: ...`;
  - gcc's `# N "file"` markers and `#line` move the locations of the
    lines after them (the lexer for gcc -E input, `pp:remark` under
    `-P`);
  - the C the compiler brings with it (softfp, the long long helpers) is
    a file of its own.
- **Backslash-newlines** are now counted, in c4lc and c4fc both
  (`lex:splice`, `SPLICES`). A splice still keeps the line, so a
  multi-line `#define` stays one line for the preprocessor. The newline
  that ends the logical line counts the spliced lines too. Before this,
  every line after a continuation was one short, and `__LINE__` was
  wrong with it.
- **Statements.** Under `-g`, `p:stmt` wraps each statement in `(line
  LOC STMT)`, and `p:fnlocs` keeps each function's name and closing-brace
  locations.
  - T1 folds through the wrapper.
  - T3 and T4 judge and splice copies with the wrappers taken out
    (`t:unline`), so what they inline does not change. Spliced code has
    the call's line, not the callee's.
- **Line items.** The generator emits `(line LOC)` before a statement's
  code, and `(func NAME LOC)` and `(line LOC)` before a function's label.
  - A loop's code after its body, a `for`'s step and the jump back, goes
    on the loop's line.
  - The exit at the closing brace goes on the brace's line.
  - Bodies the compiler makes, such as `<udiv>` and `<stub>`, have line 0.
- **c4opt** steps over the items in every window (`opt:reals`,
  `opt:skip`). A rewrite's items follow what it put in, and `dead` keeps
  them. So the passes make the same decisions, and a row describes the
  code that follows it. The instruction count that decides the fixpoint
  leaves the items out.
- **`c4r:encode`** gives items size 0 and makes the map (`c4r:smap`).
  Where two rows start at one place, the later wins. A row that repeats
  the one before is dropped, and so is one at the end of the code. Only
  files that something points at are listed.

**Measured** on `games/rott/rt_actor.c` (319 KB, the largest unit here;
wolf3d is not fetched), compiled `-O -mfuse` by c4sp32:

| | `-g0` | `-g` |
|---|---|---|
| time | 91.8 s | 89.9 s (no cost the clock can see, CRC included) |
| object | 386,784 bytes | 398,948 bytes (+3.1%) |
| map | | 12,147 bytes: 1 file, 172 functions, 4,307 rows, 2.82 bytes a row |

**Linking (S2).** c4rlink reads each object's map (`C4ROPT_SRCMAP`) and
writes one for the image, after S (`link_srcmap`, `c4r_write`). Linking
concatenates code in command-line order and drops nothing, so the merged
map is the objects' maps, rebased:
- the file tables are unioned by path. The first object to name a path
  gives its size and CRC, and an object that names it with others gets a
  warning;
- function starts and row offsets move by the object's code offset;
- the rows follow in object order. An object without a map gets one row
  of line 0 at its start, so that the row before does not claim its code.
  So does an object whose first row is past its start.

`-s` drops the map with the symbols. `-g0` drops only the map, for a
dynamic image, which keeps its symbols. When no object has a map, the
image is the bytes it was before maps. c4rstrip drops the map.

C4IX's loader keeps a `-fpic` library's file for every later task, and
now keeps it only up to the end of S (`mod_trim`). The libc built `-g`
is 588,514 bytes, and its cached copy 577,330, which is the size of the
libc built `-g0`.

**The images the explorer lists (S2).** They are built `-g`, ahead of
S6's default, so that the Code Explorer shows them line by line. These
are the games (wolf3d, doom, tyrian and rott, for C4IX and the bare
machine) and all of C4IX: kernel, libraries, libc, userland, desktop.
- The Makefile's `IMG_G` (`-g`) goes to the games' compilers and to
  build-images.sh. `make IMG_G=-g0` builds the images without maps.
- `.img_g` holds its value, so a change remakes what it compiled.
- C4IX's own `cc` writes a map with `-g` since S3 (39bab69, 2026-10-29),
  but C4IX's own builds do not pass it. So the tests that hold a build
  inside C4IX to the host's image (test-libjs, test-c4ix-smp,
  test-c4ix-rebuild) compare up to the end of S
  (`libjs/tests/c4r-body.py`), which is every byte a loader reads.
- test-libjs checks that the images have maps.

**c4opt-run (S2).** `c4r:smap-carry` puts a decoded image's map back
into its code as the generator's items, ahead of what is at each offset,
and its files into `c4r:srcfiles`. The passes step over the items as
they do over c4lc's, and the encode makes the map of the new code. A
function that ends before the next one starts gets a `(func false 0)`
item at its end. `c4r:smap` ends the function before it there, so the
code of an object linked without a map is not counted in the function
before it.

**Tests**, in `make test-srcmap`:
- S0's fixture, a map made by hand (`c4r-mapfixture.lisp`):
  - c4rdump `-l` reads it back, and c4r-roundtrip is exact on it;
  - it runs the same in c4m, c4l, c4mp, oisc4, c4m32, libjs and the c4bb
    simulator;
  - c4opt keeps the lower-case chunk and carries the map;
  - c4rstrip drops the trailer;
  - a damaged image is refused, not crashed on.
- S1's probe, `src/tests/srcmap_probe.c` with its header, compiled `-g -O
  -minline`:
  - its pinned map has the header's function at the header's lines, a
    macro's code at its use, a `for`'s step on the `for`'s line, and an
    inlined call at the call;
  - it prints `__LINE__` counted past a backslash-newline;
  - then the invariant.
- S2's `src/c4sp/tests/srcmap-link.sh`:
  - srcmap_probe.c and srcmap_link.c are compiled `-g -c`, with
    test_link_b.c compiled `-g0` between them, and linked. The map must
    be the one the script works out from each object's `c4rdump -l`. It
    must have srcmap_probe.h, which both include, once, and a line-0 row
    where test_link_b starts;
  - c4cc's build of c4rlink, run by B4KE under C4KE, writes an image of
    the same size, and the image runs;
  - a 32-bit link writes the same map bytes;
  - `-s` and `-g0` write no map, and `-g0` is the image linked from
    `-g0` objects;
  - c4opt-run on images compiled `-g`, and on the linked image, writes
    the code it writes for the same image without a map. Every row of its
    map is at an instruction and names a line the image's map had. The
    functions keep their names, and the line-0 row of the object without
    a map stays outside every function.

**Done since**: S3, c4sc and `cc -g` (39bab69, 2026-10-29), for the
IDE's Code pane; and on 2026-11-12 a function's row at its name, and
rows for initialised locals and a switch's dispatch (16b3644).

**Variables (SVAR, 2026-12-24)**, for the debugger (plan-debugger D10):
with `-g`, `g:function` and `g:declstmts` note each parameter's and
local's name, frame offset, kind, type and size as they lay the frame
out (`g:svcur`), and `c4r:encode` writes them as the SVAR chunk before
SMAP (docs/c4-explorer.md 2.6). The code is untouched: without `-g`
nothing is noted, and with it the image is the same up to the end of S.

**Still to come**:
- S4 and S5: c4fc and c4cc;
- S6: maps on by default.

### 14.35 A long long made a `_Bool` without a cast (2026-12-28)

At 32 bits a long long is two words, and its value in A is where they are.
A cast to `_Bool` already made it `x != 0LL`; anywhere else C converts (an
assignment, a compound one, a local's initializer, a `return`, a
prototyped argument) c4lc stopped: "a long long made a _Bool without a
cast", refused rather than cut to the low word. PostgreSQL 17's search
without SIMD (`port/simd.h`, `vector8_has_le`) stores a 64-bit mask in a
`bool` so, and its JSON lexer and UTF-8 checks use it (study-mariadb.md,
gap F10).

**c4lc** (`c4lc-gen.lisp`): `g:convert!` and `g:sconv!` make a long long a
`_Bool` with `g:llbool!`: the value's address pushed and `__c4ll_nz`
called, as the truth of a condition is (`g:texpr`). At 64 bits a long long
is the word, and the conversion was the word's already. No unit that
compiled before compiles differently: each such conversion was a stop.

**c4fc** has no `_Bool`.

`src/tests/c4lc_llbool.c` (test-c4lc-vla, gcc's golden): each conversion,
a mask whose low word is 0, the top bit, -1, and simd.h's function itself.

### 14.36 A comma expression as `?:`'s middle operand (2026-12-28)

C's grammar is `logical-OR-expression ? expression : conditional-expression`:
the middle operand is a whole expression, commas and all, so `c ? f(), 1 :
0` is `(f(), 1)` when `c` holds. c4lc read it as an assignment expression
and stopped at the comma: "expected colon in conditional". PostgreSQL 17's
`pgstat_should_count_relation` and `INSTR_TIME_SET_CURRENT_LAZY` (13 of its
units) and SQLite's `putVarint32` are written so (study-mariadb.md, gap F2).

**c4lc** (`c4lc-parse.lisp`): `p:climb` parses the middle operand with
`p:fullexpr`, which makes a `(comma ...)` node as a statement's would. The
third operand stays a conditional expression. Only units that stopped at
such a comma compile differently.

**c4fc** still reads an assignment expression there (`parse.f` defines
`FULLEXPR` after `EXPR`).

`src/tests/c4lc_condcomma.c` (test-c4lc-vla, gcc's golden): PostgreSQL's
and SQLite's macro shapes, an assignment in the middle, a middle not taken
(its calls not made), and a nested one.

### 14.37 `sizeof` of a call in a constant expression (2026-12-28)

A constant expression may ask `sizeof` of any expression, which names a type
and is not evaluated: `sizeof (f (x))` is the size of what `f` returns,
and `f` is not called. c4lc's constant folder (`p:ctyof`) typed variables,
members, `[ ]`, `*`, `&`, casts and `++`/`--`, and stopped at a call: "sizeof
of this expression is not a constant here". PostgreSQL without
`_Static_assert` checks its list macros' types with `StaticAssertStmt`'s
fallback, `((void) sizeof (struct { int static_assert_failure : COND ? 1 :
-1; }))`, and `dlist_container (T, m, dlist_tail_node (&h))` puts
`sizeof (dlist_tail_node (&h))` in that width: 23 of its units
(study-mariadb.md, gap F4).

**c4lc** (`c4lc-parse.lisp`): each prototype and definition notes its
name and return type (`p:fnrets`, emptied with `p:gvars` for each unit),
and `p:ctyof` types a `call` node by it. A call to a function not declared
before it stops, as before, with its name. A call through a pointer
(`calle`) is not typed here. And `&p->m` of a struct member, which the list
macros ask of their head (`sizeof (&lock->procLocks)`): `p:carray?` took
any member whose record has a byte count for an array, and a struct
member's has one too; it is an array only when its type is not a struct's
(`p:svalue?`). And an operator's result (`p:ctyop`): PostgreSQL's
`pg_atomic` macros ask `sizeof (startptr + count)`, two 64-bit unsigneds,
whose sum C makes an `unsigned long long`: a pointer's type for `+` and `-`
on one, `int` for a pointer difference, then the floats, the long longs,
and `p:uac` for the rest; a shift is its left operand promoted, a
comparison or `&&` an `int`, a number its own type.

**c4fc**: its bit-field widths take a constant expression without `sizeof`
of an expression (unchanged).

`src/tests/c4lc_szcall.c` (test-c4lc-vla, gcc's golden): PostgreSQL's
assertion as it expands, with calls, members, a local, `&` of a struct
member and a null pointer's member, in a bit-field's width and an array's
size, and the calls counted (none made). All 23 of PostgreSQL's units that
stopped here compile: one needed the call, 21 the struct member, and
xlog.c the operator.

### 14.38 Functions that return function pointers (2026-12-28)

`T (*f(A))(B)` declares a function `f` taking `A` that returns a pointer
to a function taking `B` returning `T`; `T (*(*p)(A))(B)` declares a
pointer to such a function. c4lc read neither: "bad global declaration"
for the first, ") in a function pointer declarator" for the second.
SQLite's `sqlite3_vfs.xDlSym`, `unixDlSym` and `sqlite3OsDlSym` are
written so, and its cast of `dlsym` is the second's abstract form
(study-mariadb.md, gap F1).

**c4lc** (`c4lc-parse.lisp`): every function pointer is a word here, so
both are read by taking the returned pointer's type from `(B)` first:

- `p:fnptrdecl` sees a group in the group, `( * ( *`, and `p:fnptrnest`
  takes the inner tokens, reads `(B)` after them as the returned
  pointer's type, then reads the inner tokens, `(*p)(A)`, as a
  declarator of their own with that type for their `T`. A group may be
  one again, and the name may be missing (a cast, `sizeof`) or an
  array. Members, locals, parameters, typedefs and type names all go
  through `p:fnptrdecl`.
- `p:declarator` (file scope) sees `( * NAME (` and `p:fnretfn` puts
  `(A)` back after the name, as a function typedef's declarations do,
  and reads `f`'s prototype or definition returning the pointer's type.
  A block-scope prototype of such a function is still refused.

Only units that stopped at such a declarator compile differently.

**c4fc** reads neither still.

`src/tests/c4lc_declfn.c` (test-c4lc-vla, gcc's golden): a prototype and
a definition, a definition with none before it, struct members, a local,
an array of them, a parameter, a cast, `sizeof`, and calls through each.

### 14.39 Case labels in blocks inside the switch (2026-12-28)

C allows a `case` or `default` label anywhere in a switch's statement,
not only at the top level of its braces: Duff's device puts them in a
`do` loop's body, and SQLite's amalgamation puts some in an `if`'s block.
c4lc took them only at the top level, as c4cc did, and stopped at one in
a block: "semicolon" (study-mariadb.md, gap F3, whose stand-in was
`nestfix.py`).

**c4lc** (`c4lc-parse.lisp`): while the parser is in a switch's body
(`p:swdepth`), `p:stmt` reads a case or default label as a label of its
own, `$caseN` (`p:nestedcase`), and records it for the innermost switch.
`p:switchstmt` then begins the switch's items with `case C: goto $caseN;`
for each. So the generator, the optimizer and the inliner see a goto and
a label, which they all handled already (M7b): a function with one is not
inlined, and no branch with a label in it is dropped as dead. A switch in
a nested block keeps its own labels. Only units that stopped at such a
label compile differently.

**c4fc** still takes them at the top level only.

`src/tests/c4lc_nestcase.c` (test-c4lc-vla, gcc's golden): Duff's device
at each remainder, labels in an `if`'s block, a nested block, a `while`'s
body and just before a `}`, two in a row, a nested default, and a switch
in a nested block with nested labels of its own.

### 14.40 Calls through pointers to variadic functions (2026-12-28)

A direct call to a variadic function passes the arguments past the named
ones as c4cc did: `__c4cc_make_va` bundles them, and the va pointer it
gives fills the one slot after the named parameters, where the callee's
`va_start` looks. A call through a pointer passed every argument as
written, and a pointer's type did not say whether the function was
variadic, so a variadic function called that way took its first extra
argument for its va pointer. SQLite calls libc's `fcntl` through
`osFcntl`, a pointer from its syscall table cast to `int (*)(int, int,
...)`, and a file lock's `struct flock *` was read as a va pointer: a
page fault at the first file database (study-mariadb.md, gap F12).

**c4lc**: a parameter list with `...` is always parsed (`p:vaparams?`) and
gives a function pointer type of its own, whose `p:fnsigs` entry carries
ARGC, its named parameters and the va slot (`p:newfnty/va`; `p:fnfind`
keeps variadic and plain signatures apart). A call through a pointer of
that type, a variable's (`g:call/n`) or any other expression's
(`g:callexpr/2`, casts included), pushes the named arguments converted to
their types and the rest with C's default promotions, then bundles the
rest as a direct call does (`g:vabundle`). Only units that call through
such a pointer compile differently.

**c4fc** still passes them as written.

`src/tests/c4lc_vaptr.c` (test-c4lc, through the preprocessor beside
c4lc_vwide's, plain, -O and -minline at 32 and 64 bits; gcc's golden): local, global,
typedef, array and struct-member pointers, SQLite's generic table cast
back at the call, fcntl's shape (two named, a pointer written through),
a string, no extra argument at all, and direct calls as before.

### 14.42 && and || are 1 or 0 (2026-12-29)

c4's `a && b` is `a; BZ L; b; L:` and its `a || b` `a; BNZ L; b; L:`,
which leave in A the operand that decided: `s && 5` was 5, `!s || 7` 7,
and `p || n > 0`, with p a pointer, p. C has 1 or 0 (6.5.13, 6.5.14). A
test needs no more than c4's, and most of these are tests; a value is
another thing. SQLite's index range scan (where.c) looks its seek opcode
up as `aStartOp[(start_constraints<<2) + (startEq<<1) + bRev]`, with
`start_constraints = pRangeStart || nEq>0` and `startEq = !pRangeStart
|| pRangeStart->eOperator & (WO_LE|WO_GE)`: the pointer, shifted, read
far past the table, and a `select ... where y > 1` on an index killed
sqlite3 at both word sizes (study-mariadb.md, F16).

**c4lc** (`c4lc-gen.lisp`): where an && or || has its value used, an
operand that may be other than 1 or 0 (anything but a comparison, a `!`,
or a float, whose truth is a comparison) is made 1 or 0 (`g:normbool!`:
PSH, IMM 0, NE): for &&, the right one (a left one that decides is 0
already); for ||, both, the left before its BNZ. A test's expression
(`g:texpr`: an if's, a loop's, ?:'s and !'s, `g:truthof`) and a
statement's whose value goes nowhere (`g:effect/0`) have c4's code
still. `c4lc-tree.lisp`: `1 && b` and `0 || b` fold to b only when b is
1 or 0 itself, and to 1 or 0 when b is a constant (so an `if` on `1 &&
0` is folded away, as before), else stay for the generator, which makes
them b alone in a test, as before, and b's 1 or 0 elsewhere; `5 || b` is
1, `0 && b` 0.

**c4fc** has the same, line for line (`gen.f`'s TGEN, NORMB,, KNUM?,
KNUMCORE; `tree.f`'s BOOLV? and FOLD), so the two compilers' code stays
the same; test-c4lc-vla runs `c4fc_logval.c` (no long long or floats,
which c4fc has not) through c4fc against gcc's answers. test-c4lc's
`c4lc_l2.c`, whose output must be
c4cc's (c4's own compiler, c4's values), prints `x != 0` for its
`x = 0 || side(8)`. test-c4lc-vla: `c4lc_logval.c` (gcc's golden,
at 32 and 64 bits, plain, -O and -minline): values assigned, returned,
passed, indexed, shifted, summed, from pointers, ints, chars, long longs
and floats, nested, with constants, short-circuiting counted; the same in
tests; SQLite's lookup.

### 14.43 Long long values in a brace initializer, with casts (2026-12-28)

A global's brace element is folded one of two ways. An integer constant
expression goes to `p:initconst`, whose evaluator works on all of a long
long's 64 bits at 32 bits (E1). Anything with a string, a float, an `&`,
a name that is no constant or a type name goes to `p:cfold`, which also
folds addresses but works in the word. A cast is a type name, so at 32
bits `{ "admin", ((AclMode) (1 << 9) & 0xFFFFFFFF) << 32 }`, AclMode an
unsigned long long, had its shift done in the word: 512, not 512 << 32.
PostgreSQL's `role_priv_map[]` holds `ACL_GRANT_OPTION_FOR(ACL_CREATE)`
so, and `pg_has_role(..., 'MEMBER WITH ADMIN OPTION')` answered as
'MEMBER' did (its privileges test; study-mariadb.md, gaps X1 and F14).

**c4lc** (`c4lc-parse.lisp`): at 32 bits `p:foldscan` takes a cast to an
integer type (int, unsigned, long, short, char, signed, qualifiers, or a
typedef of an integer type: `p:intcast-end`) for no type name, and an `&`
after an operand for the binary one, not an address (`p:foldscan/p`'s PO):
so such an element is an integer constant expression still, and
`p:initconst` folds it. At 64 bits a long long is the word, `p:cfold` gets
it right, and nothing changes there (`p:initconst` does not yet type a
cast to unsigned long long at 64 bits as `p:cfold` does).

**c4fc** has no long long.

`src/tests/c4lc_llinit.c` (test-c4lc-vla, gcc's golden): PostgreSQL's
table, mixed members with negative and shifted long longs and casts to
short and unsigned char, an array of unsigned long longs built with casts,
and a scalar for comparison.

### 14.44 Hex and octal literals have C's types (2026-12-29)

c4's rule (14.3) kept an unsuffixed literal a signed int however large,
and `-conforming` gave C's types (14.19) only where it was asked for,
which C4IX's `cc` never does. So without it `0x80000000` was -2^31 at
32 bits: `0x80000000 / n` was negative, `0xFFFFFFFF / 7` 0, `0xF0000000
>> 28` -1, `0x80000000 > 0` false; and at both word sizes `0xFFFFFFFF +
(unsigned long long) 1` wrapped or did not as the word did, and `-1 <
0xFFFFFFFF` was true (study-mariadb.md, F15).

**c4lc** (`c4lc-lex.lisp`, `lex:chex`): a hex or octal literal is typed as
`-conforming` types every literal (`lex:ctok`): unsigned int from 2^31 to
2^32-1, then long or long long, then unsigned past the signed range, the
`u` and `l` suffixes as C has them. A decimal literal keeps c4's rule
without `-conforming`. The C c4lc splices in itself (`p:llsrc`,
`p:fpsrc`) is lexed with c4's rule still (`p:withll`, `p:withfp`).

**c4fc**'s lexer (`lex.f`, HEXK) types them so too, at 64 bits, its one
word size, so its tokens stay c4lc's (test-c4fc lexes the tree with
both). test-c4lc-vla: `c4lc_hexlit.c` (gcc's golden) at 32 and 64 bits,
plain, -O and -minline: division, shifts, wrapping, comparisons with
ints, negation, widening to 64 bits, octal, a table's initializer,
literals past 32 and past 63 bits, and small ones and suffixes as
before.

### 14.45 `-mlp64`: four-byte ints at 64 bits, storage (plan-lp64 L2a, 2026-12-28)

At 64 bits c4's `int` is the word (14.1). Real 64-bit Unix is LP64: `int`,
`unsigned`, `int32_t` and `float` are 4 bytes, `long`, pointers and
`size_t` 8. PostgreSQL's tuples, pages and catalog structs are laid over
those 4-byte types (~/gate/plans/plan-lp64.md, which measured why c4's own
code stays as it is: about 8,100 places in it take `int` for a word).
`-mlp64` gives a unit the LP64 model; `-milp64` is today's, and the
default. At 32 bits both are ILP32 and change nothing. This is the
storage half; what an `int`'s arithmetic gives is L2b's (14.46), so a
value past 32 bits is cut where it is stored, as it would be in C's 4
bytes, and not before.

- **Sizes:** `int`, `unsigned`, `__c4_int32` and `float` are 4 bytes and
  4-aligned (`p:w4?`, `t:w4?`, `g:w4?`: the parser's, the tree pass's and the
  generator's sizes agree). Arrays and members pack by them, so struct
  layout is gcc -m64's (`p:slayout` as before, with these sizes); a bit-field
  of an `int` type has a 4-byte unit.
- **Function pointers are pointers.** c4 has typed a pointer to a function
  returning `void`, `char` or `int` as `int` (14.25). Under `-mlp64` every
  function pointer has a type of its own (`p:fnsig`), 8 bytes, so a table of
  them is a table of pointers.
- **Loads and stores:** `LW` (an `int` or `int32_t`), `LWU` (an `unsigned`
  or a `float`) and `SW`, the 4-byte opcodes (plan-lp64 L1), wherever such a
  value is in memory: globals, members, elements, through pointers, and a
  local or a parameter in its word slot, read and written by its low four
  bytes there (so `*&i` and `i` agree). An `unsigned` load needs no mask:
  `LWU` zero-extends. Initialized data writes 4 bytes for each (`g:put4`),
  and a wide string's characters are 4 bytes (`wchar_t` is an `int`).
- **An address cannot initialize a 4-byte int** (`int x = (int)&y;` at file
  scope, or such an element): an error, as gcc's. A pointer's or a function
  pointer's slot is patched as a word, as always.
- **The image says it:** an `-mlp64` object or image is format version 4
  (c4r.lisp's `c4r:lp64`): v3's layout, its ints 4 bytes. load-c4r.c loads
  it. c4rlink links only units of one model and writes theirs, an LP64
  program's `-l` libraries at `/lib/lp64/`, and C4IX's loader refuses a
  library of the other model (plan-lp64 L3; src/c4cc/README.md's format).
- **Headers** are told by `__LP64__`, `_LP64` and `__c4_lp64__`, defined
  by both drivers (c4lc.lisp, c4sc's body.h) under `-mlp64` at 64 bits.

Measured: the 6,432 compiles of the 2026-12-26 full compare run (the
64-bit disk, the 32-bit images, the CD), without the flag, are the same
bytes before and after (helios ~/gate/lp64/cmp-l2a.txt).

Tests: `c4lc_lp64.c` (sizes, offsets, a struct's bytes, strides, extending
loads, neighbour-keeping stores, initialized data, an address-taken local,
bit-fields, function-pointer tables, floats, a wide string), gcc -m64's
golden at 64 bits by the Lisp and lc64, gcc -m32's at 32, in test-c4lc
plain, `-O` and `-minline`.

### 14.46 `-mlp64`: C's int at 64 bits, semantics (plan-lp64 L2b, 2026-12-29)

14.45 made `-mlp64`'s ints 4 bytes in memory and left their arithmetic
the word's. This is the other half: under `-mlp64` on a 64-bit target the
unit computes as gcc -m64 does. At 32 bits, and without the flag, nothing
here changes (every rule below asks `p:lp?`, `g:lp?` or `t:lp?` first).

- **`int` is C's 32-bit int.** It takes `__c4_int32`'s machinery (14.19)
  whole: kept sign-extended in a word, a result that can leave the range
  (`+ - * << /`, unary `-`, the value of `++x` and `--x`) cut back, and a
  conversion to it from anything wider (a cast, an assignment, a return,
  an inlined call's argument) cut too. The cut is `SXW` (plan-lp64 L1),
  one instruction, where `int32_t` at ILP64 spends six. `g:i32?` (and
  `p:i32?`) is "int32_t, or -mlp64's int"; `g:i32t` the type an int32
  operation gives, `int` here. `__c4_int32` is `int` under `-mlp64`, as at
  32 bits, so `int32_t` and `int` are one type, as in C. Plain and signed
  int, enums, the implicit int and the promotions of the narrow types were
  `p:INT` already, so `p:specdone` and the promotions needed nothing new:
  what changed is what `p:INT` means to the generator, `p:tfold`
  (constants fold at 32 bits) and `p:convval`.
- **Conversions are C's.** int meets long (`p:LL`, the word) in long, and
  long from int is the sign-extended word itself; int from long, from a
  pointer or from an unsigned is cut and sign-extended; `unsigned` stays
  32 bits, masked. The usual arithmetic conversions were already C's with
  `long` a type of its own (14.23).
- **Literals** take C's types: `-mlp64` at 64 bits turns on `lex:cnums`
  (14.19), whatever `-conforming` says: `2147483648` and `4294967295` are
  `long`, `0x80000000` is `unsigned`, `0x100000000` `long`,
  `0xFFFFFFFFFFFFFFFF` `unsigned long`. An unsigned long constant past 2^63
  keeps its type in an initializer (`p:lpuns?`), so a double it initializes
  is its value; c4 had read its bits as a negative word.
- **`?:` takes C's type** (`g:lpcond`), not the else-arm's (14.1): two
  arithmetic arms meet in the usual conversions, each converted to it; a
  pointer or a function pointer against an integer (its null constant) is
  the pointer. So `(k ? p : 0) + 1` steps by elements and `(k ? 1L : i) * i`
  is a long product. The parser types no `?:` beyond folding one.
- **`sizeof` is `unsigned long`** (`p:szty`, `g:szty`; plan-lp64 Q6), C's
  `size_t` at LP64, so `-1 < sizeof x` is false, as gcc has it. ILP64's
  signed size (14.25) is unchanged.
- **A case label** is converted to the type the switch's value promotes to
  (`g:swcase`): `case 0x80000000:` of an int is INT_MIN.
- **Warnings**, as gcc's: "cast from pointer to integer of different size"
  (a pointer, a function pointer or a function's name made a `char`,
  `short`, `int` or `unsigned`; not a `_Bool`) and "cast to pointer from
  integer of different size" (one of those made a pointer, unless it is a
  constant). They name the function and the line, and the compile goes on.
  They are printed as c4lc's other warnings are (the const ones), on its
  standard output: c4sp has no standard error.
- `sizeof L"..."` counts 4 bytes a character, `wchar_t` being an int.

What is not done here: libc's LP64 forms (`va_list` a `long *`, the
printf and scanf widths, `size_t`, malloc's alignment) are plan-lp64
L5's, in libc's LP64 copy, /lib/lp64/libc.c4s (src/c4ix/libc/README.md,
"Two copies"); `c4lc_vwide.c` and `c4lc_lp64b.c` read their bundle's
words as longs under `__c4_lp64__` themselves. An enum constant past
INT_MAX is still `int` (gcc makes it unsigned).

c4lc's builtins were typed `int` (L2b's limit); since plan-lp64 L6, under
`-mlp64` at 64 bits, those that give an address (`malloc`, `realloc`,
`memset`, `memcpy`, `__c4_ops_list`, `__builtin_alloca`, a VLA's
`__builtin_vla`) are `void *` (`g:sysptrs`), and those that give a machine
word (`__c4_opcode`, `__opcode`, `__builtin`, `__c4_invoke`, `__c4_signal`,
`install_trap_handler`, `__c4_cas`, `__c4_xchg`, `__c4_fadd`,
`__c4_cycles`, `__time`) are `long` (`g:syswords`, `g:systy`). As `int`,
sizeof gave 4, arithmetic on the result was an int's, cut to 32 bits (an
address past 2 GB lost its top half), and `char *p = malloc(n)` was warned
of. The rest stay `int`, and ILP64's and 32 bits' types are unchanged.
A char pointer's difference (`p - q`, both `char *`) is a `long` under
`-mlp64` too; it had the pointer's type, as at ILP64, so `(int)(p - q)`
was warned of as a pointer cast.
Test: `c4lc_lp64c.c`, one golden for gcc -m64 and -m32 and c4lc in both
models.

Measured: the 6,432 compiles of the full compare run, without the flag,
are the same bytes before and after (helios ~/gate/lp64/cmp-l2b.txt).

Tests: `c4lc_lp64b.c` (int wrap in globals, locals, members, elements and
through pointers, ++ and -- and the compound assignments, folded
constants; promotions; int against long and unsigned, in calls, returns
and assignments; tables of function pointers; a variadic's int and long
arguments; under `__LP64__` the literals' types, `?:`, `sizeof`'s type and
a case label), gcc -m64 -fwrapv's golden at 64 bits by the Lisp and lc64,
with both warnings, gcc -m32 -fwrapv's at 32 with neither, plain, `-O` and
`-minline`; and the batteries `c4lc_m4 m9 long size fnret h16 u8 uint i32
cnum edgaps vwide` under `-mlp64` at 64 bits against their goldens, which
are gcc -m64's answers (test-c4lc).

### 14.47 The difference of two char pointers (2026-12-28)

`p - q` of two pointers of one type is C's `ptrdiff_t`, a `long`: the word,
signed (`g:WLONG`; an `int` on a 32-bit target, where the two are one type).
c4lc made it so for every element size but one: with `char *`, `unsigned
char *` and `void *` (void is char), whose difference needs no division, it
kept the pointers' own type, in `g:typeof` and in `g:expr` alike. The number
was right; what it met was not. Against an `unsigned int` a pointer is no
`long`, so at 64 bits `(p - q) < 1u` and `(p - q) * u` took the unsigned
answer where C takes the signed one, and `sizeof (p - q)` was a pointer's
size (the same 8, by luck). Found by plan-lp64's measurement, where it made
`(int)(s - q + 1)` look like a pointer cut to an int (~/gate/plans/plan-lp64.md
section 8). c4fc's type rule (`CT` of `n_bin`, gen.f) had the same test and
has the same fix; its code was already right.

The difference itself is still one `SUB`. What changed, over every compile
of the 2026-12-26 full compare run (6,432: the 64-bit disk, the 32-bit
images, the CD), by the compiler before and after (helios ~/gate/lp64,
cmp.sh and cmp-new.txt): 6,282 are the same bytes, 100 fail alike before and
after (their inputs are made in other trees), and 50 differ, 20 at 64 bits
and 30 at 32, none failing:

- 33 only reorder: an operand that is a difference is now a `long`, so it is
  no longer moved to the left as a pointer is (strlcat, Dropbear's compat.c,
  Busybox's ash, vim, c4m.c, the c4bb firmware);
- 7 are 2 or 3 words shorter for the same reason (`5 + (last - in)` is no
  longer stepped as a pointer: zlib's inffast, pcre2, mc, NetSurf, Simon
  Tatham's net.c), and 4 one `ADD` longer, a constant no longer folded into
  a pointer's step (vim's userfunc.c and message.c at both sizes);
- 6 now give C's answer where they did not: at 32 bits a difference widened
  to a `long long` takes its sign (vim's evalfunc.c and strings.c, eight
  sites of `(varnumber_T)(p - q)`, whose high word was 0); against an
  `unsigned long` it orders as unsigned (vim's highlight.c at both sizes,
  NetSurf's libnsbmp); and divided by a `size_t` it divides unsigned, by the
  helper (glib's gqsort.c), as C has it.

Tests: `c4lc_pdiff.c`, gcc -m32's and -m64's goldens, in test-c4lc plain,
`-O` and `-minline`, and in `C4FC_GEN_SWEEP`.


### 14.48 `sizeof` of a call without parentheses (2026-12-29)

`sizeof f (x)` is `sizeof (f (x))`: a postfix expression's call is part of
sizeof's operand. c4lc folded the parenthesized form (14.37) but made
`int s[sizeof tail_node (&h)]` a VLA, as its scan for a run-time size
(`p:vlasize?`) skipped the operand with `p:vlaskip`, whose `p:skippost`
took `[...]`, `.m` and `->m` after a name but not a call's parentheses,
and went on into the arguments, where `h`, no constant, made the size
run-time (a 643-byte object where the parenthesized form gives 215; the
c4cxx session found it). `sizeof narrow ()` folded already: no name in
its arguments.

**c4lc** (`c4lc-parse.lisp`): `p:skippost` skips a call's `(...)` too, for
`p:vlaskip` and for `p:skipunary` (a global initializer's scan,
`p:foldscan`).

test-c4lc-vla: `c4lc_szcall.c` (gcc's golden) asks the bare forms' sizes
-- an array sized by two calls, a bit-field's width, a double's -- and
`c4lc_szbare.c` is compiled with and without `-D SZ_PAREN` at 32 and 64
bits: a local array, a two-dimensional one and a static global sized so,
whose objects must be the same bytes.

### 14.49 `-mlp64`: a local int array's initializer, 4 bytes an element (plan-lp64 L7, 2026-12-29)

A block-scope array given a brace list (or `L"..."`) is filled by stores
after ENT (`g:eminit/0`): bytes for a char array, two bytes for a short
one (`g:linit/half`), and otherwise a word a step (`g:linit/word`, LEA's
word offsets). Under `-mlp64` an int, unsigned, int32_t, float or wchar_t
element is 4 bytes, and its array's frame room 4 bytes an element, but its
stores were still a word a step: element i landed at 8i, the odd elements
were left 0, and the second half of the list was written past the array
into the locals beside it. PostgreSQL's `index_build` has
`const int progress_index[] = { ... }` in a block beside its `int
save_nestlevel`, which then held 15 (`PROGRESS_SCAN_BLOCKS_TOTAL`), and
`AtEOXact_GUC` failed its assertion (or, without asserts, the buffer pins
went wrong later: initdb's `VACUUM FREEZE`).

**c4lc** (`c4lc-gen.lisp`): such an array's mode is 4 (`g:w4?`), and
`g:linit/w4` stores each element with SW at 4 bytes a step, as a global's
array is laid out (`g:delems`' 4). Long lists already went by a template
of the array's bytes (`g:ltemplate`, `g:iput`), which was right. At ILP64
and at 32 bits nothing changes (`g:w4?` is false there).

**c4fc** is ILP64 only (plan-lp64 Q8).

`src/tests/c4lc_lp64d.c` (test-c4lc, one golden for gcc -m64 and -m32,
the Lisp and lc64 with and without `-mlp64`, lc32): index_build's shape,
int, unsigned, int32_t, short and char lists with their zero fill and
their neighbours, a long list and a long zero fill (the template), floats,
wide strings, and a function entered again.

### 14.50 A parameter with no type beside one with a type (2026-12-30)

`long double f(long double x, y)` is no prototype C has: once one parameter
has a type, each must (C11 6.7.6.3; gcc refuses it). c4lc took y for an
int, as it takes a K&R list's names (`int f(a, b) char *a; ...`, M13),
and said nothing, which hid a bug in libc's two-argument long double
wrappers until gcc compiled them (fixed on c4pc-mathl).

**c4lc** (`c4lc-parse.lisp`, `p:params/2`, `p:noty!`): a list with a
parameter that has a type and one that is a name alone stops: "the
parameter y has no type, in a list whose x has one". A list of names alone
is K&R's still, an int each until `p:krdecls` says otherwise; `...` after
names counts as a type.

test-c4lc-vla: the error, with the names, for `long double f(long double
x, y)` and for a name before a typed one, and K&R's `int f(a, b) char *a;`
as before.

### 14.51 `-mlp64`: a NULL initializer is data, not start-up code (plan-lp64 L8c, 2026-12-30)

A global whose initializer `p:init` cannot take is set by `__c4lc_init`, the
unit's constructor (M9, above): `p:dyninit?` sends it there when its tokens
hold a type name, and `(void *)0` does. Under `-mlp64` libc's `NULL` is
`((void *)0)` (libc.h, plan-lp64 L5), so every `static T *p = NULL;` became
one. Nothing could tell, said M9, short of another constructor reading the
global first; writing it first is the other half. glib's `glib_init`, a
constructor, makes the quark table (`quark_ht`, gquark.c); gquark.c's own
`__c4lc_init`, after it, set the table back to NULL, and every LP64 glib
program stopped at its first `g_quark_from_static_string`.

**c4lc** (`c4lc-parse.lisp`, `p:lpnull?`, `p:nullcast`): under `-mlp64` at 64
bits an initializer that is `(void *)0` or `((void *)0)` alone is no
start-up initializer; `p:init` takes it, as a zero in the data, as it always
has in braces. At 32 bits and in ILP64, where `NULL` is `0`, nothing
changes, and a `(void *)0` written out is set at start-up still (the same
order question, which no port there has met: a follow-up).

test-c4lc: `c4lc_lp64e.c` (Lisp and lc64, `-mlp64`, plain, `-O`,
`-minline`): globals given `((void *)0)`, `(void *)0` and a macro of it, set
by a constructor before main, keep what it set; a `(char *)0` and a float
quotient, still start-up initializers, have their values.

### 14.52 setjmp anywhere a statement may have it (plan-perl P1, 2026-12-30)

C4IX's setjmp (libc's `__c4ix_setjmp`, src/c4ix/libc/posix.c) keeps its
caller's frame link and return address. longjmp comes back through them,
with sp where the call left it. So anything the statement had on the VM's
stack when it called setjmp is gone by then: an assignment's address, an
operand already pushed. A setjmp is safe only where its statement's stack
holds nothing. That means the whole condition of an `if` or a `switch`, or a
whole expression statement: the call itself, its `!` or cast, a comparison
of it with a constant, or a comma ending in one of those. sigsetjmp is such
a comma: `(__c4ix_sjmask(&b, s), __c4ix_setjmp(&b))`.

Anywhere else (`r = setjmp(b)`, `env.ret = sigsetjmp(b, 1)`,
`n = setjmp(b) == 0 ? 10 : 20`), the parser (p:sjfix, run on each
statement) makes the statement a block. The setjmp is hoisted into an if of
its own first:

    if (__c4ix_setjmp(B)) $sjN = __c4ix_jmpval(B); else $sjN = 0;

Then comes the statement, with `$sjN` where the call was. `$sjN` is an int
the block declares first, so its frame slot is taken where the statement
is, as a block's own declaration would be. c4fc numbers its locals in the
order it reads them, so it gives the same slot (c4fc's rewrite, P1b). A comma whose last operand holds the setjmp has its other operands
turned into statements before it. libc's longjmp keeps its value in word 3
of the jmp_buf, and `__c4ix_jmpval` reads it back.

The rest of the statement runs after the setjmp, which C leaves undefined
for these uses anyway (C11 7.13.1.1).

Refused, with a message:
- a setjmp that isn't the whole condition of a loop;
- a setjmp in a declaration's initializer;
- two setjmps in one statement;
- a jmp_buf named with side effects (it is read twice).

Unchanged: a setjmp that was already safe compiles to the same code. Old and
new compilers give the same bytes on every unit of the 64-bit disk and the
32-bit images (see the commit). The generator's `g:sjcall?`, which keeps S
around a setjmp in a function with alloca's words, also sees sigsetjmp's
comma.

sigsetjmp(b, 1) keeps the signal mask in words 5 and 6, with word 4 marking
it, and siglongjmp puts it back. jmp_buf is eight longs at every size: at 32
bits and at ILP64 that is the same size it was, and gcc's is one of the same
struct.

Tests are in bttest (src/c4ix/libc/tests): the assignment, a switch with
longjmp(b, 0), a member set from a longjmp 51 calls deep, setjmp inside
`?:`, `!setjmp` in an assignment, a comma's last operand, and sigsetjmp
with and without the mask. Each is held to glibc's output, at 32 bits (MMU
on and off) and at 64 bits (test-c4ix-libc64). perl 5.40 doesn't need this:
its JMPENV_PUSH is `switch (setjmp(...))`. flex's `x = setjmp()`, which its
fork rewrote, would compile unchanged now.

### 14.53 A function returning a function pointer, its name in parentheses (plan-perl P2, 2026-12-30)

`void *(*(p()))() { return &NAME; }` is perl's Configure's probe of every
function: about 400 of them. p is a function returning a pointer to a
function returning `void *`, written with its name and parameter list in
parentheses. 14.38's p:fnretfn read `T (*f(A))(B)` only, so c4lc said
"expected ) in a function pointer declarator". Configure then took every
function for missing: sigaction, snprintf, readlink, copysign and the
rest. p:fnretfn? and p:fnretfn now take the parenthesized name too.
c4lc_declfn.c has the probe's form (gcc's answer). c4fc is unchanged, as
it was for 14.38.

### 14.54 `c ? p : NULL`, and `*fp` as a value (plan-perl P3, 2026-12-30)

`?:` took its type from its second branch unless the usual arithmetic
conversions applied, so `c ? p : NULL` was a `void *` and `c ? p : 0` an
int. C (6.5.15p6) gives both p's type: a null pointer constant takes the
other operand's. perl's `OpSIBLING(o)` is
`(0 + (o)->op_moresib ? (o)->op_sibparent : NULL)`, and a member of it was
"not a struct" (builtin.c, op.c, peep.c, sv.c, universal.c). g:npcarm?
(a pointer first, then `0` or `0` cast to a pointer) makes the result the
pointer's type, in g:condtype and g:condexpr. It's a word either way, so
only the type changes, never the code. `(c ? ip : 0) + 1` is now scaled by
ip's element, as C has it.

`*fp` of a function pointer, used as a value (`if (*tab->Pushed && ...)`,
perlio.c), was a "bad dereference". It is a function designator, which
becomes the pointer again: fp's value and type (g:derefty, and g:expr's
deref). A call `(*fp)(x)` was already read as a call through fp.
The rule needs fp typed as a function pointer. At 32 bits a function
pointer with parameters is one, and so is every function pointer under
-mlp64 (perl's builds). Without -mlp64 at 64 bits (ILP64), p:fnsig types
an int-returning function pointer with no floating-point parameters as a
plain int, so `*fp` of one is still refused.

c4lc_cnull.c (test-c4lc-vla) holds both to gcc's output at 32 and 64 bits.

### 14.55 A main with more than two parameters is warned of (plan-perl P3, 2026-12-30)

C4IX's start-up calls main with argc and argv, as c4's loaders do. A c4
function finds its parameters from the last one it declares (the first is
the deepest of the words its caller pushed), so a
`main(int argc, char **argv, char **env)` takes argc as argv, and its own
caller's word as argc. Nothing failed at compile time or at the call:
miniperl read address 3, its argc, as `argv[0]` (perl's
NO_ENV_ARRAY_IN_MAIN is the port's fix). g:function now prints
`warning: main has more than two parameters: ...` for one. It's a
warning, not an error: the object is unchanged, and a main that reads
none of its parameters still works.
c4fc gives no warnings, and is unchanged. c4lc_main3.c (test-c4lc)
holds the Lisp, lc64 and lc32 to it.
