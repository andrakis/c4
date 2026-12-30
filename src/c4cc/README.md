# c4cc — the c4 compiler, retargeted to write `.c4r` images

c4cc is a fork of the front end of rswier's `c4.c`. The parser is kept, but
instead of writing opcodes straight into memory it calls a table of emit
handlers (`c4cc_emithandlers[]`, indexed by `EH_*`). `asm-c4r.c` fills that
table in and turns the result into a `.c4r` relocatable image: code, data,
relocation patches, a symbol table, and constructor/destructor lists. An image
can then be loaded by `load-c4r.c` under c4m, by `c4l.c` under plain c4, or by
the kernels in this repo.

On top of the c4 language it adds `for`, `continue`, `switch`/`case`/`default`/
`break` (a jump table in the data segment, dispatched with c4m's `JMPA`),
variadic functions (with `include/stdarg.h`), comma expressions, global and
local arrays, `extern`, `static`, and `__attribute__((constructor))` /
`((destructor))`. Its types are `int` (the machine's word), `char`, `void` and
pointers to them; `long` and `long int` are `int`, the same type, wherever a
type goes (plan-lp64 L8b, `make test-c4cc-long`), so headers that say `long`
for a word (C4IX's window.h, libgui's gui.h) compile as they do with c4lc. A
program without `long` compiles exactly as before. It is small and fast: compiling the whole C4KE kernel as a
32-bit image costs about 124 million VM instructions (see
[compiler-on-the-board.md](../../docs/compiler-on-the-board.md)), which is why
it is the C compiler carried on the build floppies.

This directory is also where the `.c4r` format and its tools (`c4rlink`,
`c4rstrip`, `c4rdump`) are documented, below. Their source is in
[`src/c4ke/bin/`](../c4ke/bin/) because they also run as programs inside C4KE.

## Build

| target | produces |
|---|---|
| `make c4cc` | native 64-bit compiler (gcc builds `asm-c4r.c`, which `#include`s `c4cc.c`) |
| `make c4cc32` | native compiler built with `gcc -m32`; writes 32-bit images for c4bb |
| `make c4cc.c4r` | c4cc compiled by itself, as a 64-bit image |
| `make c4cc32.c4r` | c4cc compiled by `c4cc32`, the image the c4bb build disks carry |

c4cc has no preprocessor: it skips `#` lines. Headers are either passed as
extra source files (the Makefile passes `include/u0.h` and `include/c4dos.h`
this way) or the source is run through `gcc -E` or the repo's own `./cpp`
first and piped in on standard input.

## Run

```
c4cc [-S] [-g] [-o outfile] file.c ...     # usage text: "usage: [-g] [-o outfile]"
```

| flag | effect |
|---|---|
| `-o outfile` | write the image to `outfile` (default `a.c4r`) |
| `-S` | also print an assembly listing, interleaved with source lines, to stdout |
| `-g` | keep static symbols in the symbol table (already the default) |
| `@file` | replaced by the whitespace-separated words in `file`; `#` starts a comment |
| `-` | read the source from standard input (last argument) |

Options must come before the source files. All source files are concatenated
and compiled as one unit. Examples, from the Makefile:

```
./c4cc -o hello.c4r src/tests/hello.c
./c4cc -o tar.c4r include/u0.h src/c4ke/bin/tar.c
gcc -E -Iinclude -I. -DC4CC=1 -D__c4__=1 -D__C4CC__=1 -D__c4cc__=1 -C src/c4ke/c4ke.c | ./c4cc -o c4ke.c4r -
```

Where the output goes depends on what c4cc is running on:

- natively: a host file;
- as `c4cc.c4r` under C4KE: the kernel's RAM filesystem, through the
  `OP_VFS_PUT` opcode (the VM has no write syscall);
- as `c4cc.c4r` under C4DOS: the DOS RAM disk, through the C4DOS API table;
- under bare c4m with neither: nothing is written, and it says
  `c4cc: output in C4KE not supported`. `-S` still works.

Input files and `@file` lists are looked up the same way: C4DOS first (so it
sees the RAM disk), then the C4KE RAM filesystem, then the host.

## Test

There is no suite for c4cc alone; it is exercised by the targets below. Of
these only `test-c4l` is part of `make test` (which also builds everything
with c4cc and runs C4KE's `innerbench`).

| target | checks |
|---|---|
| `make test-c4cc-for` | `for` against gcc's output for `src/tests/test_for.c` |
| `make test-c4l` | a switch image is refused by plain c4 (`needs JMPA`) and runs under c4m |
| `make test-link` | two modules compiled separately, linked with `c4rlink`, library mode `-r` |
| `make test-respfile` | an `@file` link produces the same image as the typed one |
| `make test-c4lc` | the c4lc differential battery compiles the same sources with c4cc and c4lc |
| `make test-c4dos-ladder32` | on the simulated c4bb: c4cc rebuilds itself to a fixed point (slow, minutes) |

## Layout

| file | what |
|---|---|
| [`c4cc.c`](c4cc.c) | front end: lexer, parser, symbol table, emit-handler table |
| [`asm-c4r.c`](asm-c4r.c) | the `.c4r` back end and `main`: command line, response files, image writer, `-S` listing. Its header comment is the format reference |
| [`../c4ke/bin/c4rlink.c`](../c4ke/bin/c4rlink.c) | linker; also `c4rstrip` |
| [`../c4ke/bin/c4rdump.c`](../c4ke/bin/c4rdump.c) | image dumper |

## The `.c4r` format

A `.c4r` is a relocatable image. By convention `.c4o` is an object meant for
linking and `.c4l` a library written by `c4rlink -r`; all three are the same
format. The header comment in [`asm-c4r.c`](asm-c4r.c) and the reader in
[`load-c4r.c`](../../load-c4r.c) are the reference.

Header (W = one machine word, so 8 bytes in a 64-bit image, 4 in a 32-bit one):

| field | size | meaning |
|---|---|---|
| `"C4R"` | 3 bytes | signature |
| Version | 1 byte | 2 or 3; 4 for c4lc `-mlp64`'s LP64 (v3's layout) |
| WordBits | 1 byte | 64 or 32 |
| MEMSZ / padding | 8 bytes | v3: the first word is the total in-memory data size, the part past DataLen being zero-filled BSS. At 32 bits the next four bytes say how much of that, at its end, is uninitialized globals (0 for unknown); c4rlink lays them out after all the data. v2: `p` filler |
| Entry | W | code offset of `main`, or -1 for an object with none |
| CodeLen | W | code segment length in words |
| DataLen | W | data segment length in bytes |
| PatchLen | W | number of patch entries |
| SymbolsLen | W | number of symbols (0 when stripped) |
| ConstructLen | W | number of constructors |
| DestructLen | W | number of destructors |

Then the segments in this order, each preceded by a one-word marker
(`C`, `D`, `P`, `c`, `d`, `S`):

- **code** (`C`): words; **data** (`D`): bytes.
- **patches** (`P`): `(type, address, value)` triples. Type -1 is a code word
  that points into code, -2 a code word that points into data, -3 a data word
  that points into code, -4 a data word that points into data. Addresses are
  word offsets into code for -1/-2 and byte offsets into data for -3/-4
  (pointer initializers of globals, switch jump tables). A positive type is a
  symbol reference, resolved by the linker. Type -5 exists only in objects:
  a data word holding a symbol's address (address a byte offset into data,
  value the symbol id); c4rlink turns it into -3 or -4, so no image a
  loader runs has one. A loader overwrites the patched
  word with the segment's load address plus value, so what the word holds in
  the file is never read; c4cc writes the value there (0 for a symbol),
  never one of its own addresses, so building an unchanged source twice
  gives the same bytes.
- **constructors / destructors** (`c`, `d`): one code offset per entry.
  Constructors run before `main`; destructors run after `main` returns, not
  after `exit()`.
- **symbols** (`S`): id, type, class and attributes (one word each), a name
  length byte, the name, and a value word. Attribute bits: `0x1` constructor,
  `0x2` destructor, `0x8` static, `0x10` extern (an object's unresolved
  name), `0x20` variadic, `0x40` array or struct variable, `0x80` common (a
  global with no initializer, which c4rlink merges with other units' copies).
- **trailer** (`X`, optional): chunks, each a tag, a length and a payload
  padded to a word. SMAP is the source map `c4lc -g` writes; c4rlink merges
  the objects' maps, and `-s` or `-g0` drops it. Every loader stops at S, so
  an image runs the same with or without one
  ([docs/c4-explorer.md](../../docs/c4-explorer.md) 2.1).

c4cc writes version 2. c4lc, c4fc and `c4rlink` write version 3, which puts
uninitialized globals in BSS. The loader accepts both.

Version 4 is version 3's layout in the **LP64 data model**: c4lc `-mlp64`
writes it at 64 bits for an object or an image whose `int` is 4 bytes and
whose `long` and pointers are a word (plan-lp64, docs/c4lc-design.md
14.45-14.46). The version byte is the model's only mark. Any other image is
ILP64 at 64 bits (`int`, `long` and pointers all a word) and ILP32 at 32
bits; `-mlp64` at 32 bits writes version 3. The format and the calling
convention are the same in both models (arguments and results are words),
so every loader maps a version-4 image as a version-3 one; a 32-bit machine
refuses it. One program is one model: c4rlink refuses to link the two, and
C4IX's loader refuses a library of the other model (src/c4ix/loader.c).

### c4rlink

```
c4rlink [-dvrs] [-g0] [-l lib.c4s] [-o outfile] [--] file1.c4r [...fileN.c4r]
        [--no-gc] [--no-fold] [--warn-common] [--start-lib member.c4o ... [--end-lib]]
```

| flag | effect |
|---|---|
| `-o outfile` | output (default `a.c4r`) |
| `-r` | library mode: unresolved symbols are allowed (writes a `.c4l`) |
| `-s` | strip: write no symbol table and no source map |
| `-g0` | write no source map, but keep the symbols |
| `-l lib.c4s` | link against a shared library: references to what it defines stay for C4IX's loader to resolve at spawn, and the image records that it needs `/lib/` + the library's base name (`/lib/lp64/` + it for an LP64 program) |
| `--start-lib` | the inputs after it are library members: each is linked only if it defines a symbol still undefined |
| `--end-lib` | the inputs after it are linked whole again |
| `--no-gc` | keep the functions nothing reaches (dropped by default) |
| `--no-fold` | keep every object's copy of c4lc's helpers (one by default) |
| `--warn-common` | name each global defined in several inputs, made one |
| `-v` / `-d` | verbose / debug |
| `@file` | response file, as for c4cc |

It concatenates the inputs, rebasing each module's code, data, patches and
constructor lists. Of the code it keeps only the functions something reaches
(the entry, the constructors and destructors, code addresses in data, and
with `-r` everything exported), and one copy of c4lc's helpers. Static
symbols stay per module. Non-static symbols are merged by name: an extern
resolves to the module that defines it. A global defined in several modules
is one object, as with gcc `-fcommon`: an uninitialized definition gives way
to an initialized one, and two initialized ones stop the link ("multiple
definition"). Two definitions of a function keep the first and warn.
Anything still unresolved is an error unless `-r` is given. The entry point
is taken from the first module that has one.

The inputs are all one data model: version-4 (LP64) objects, members and
`-l` libraries link only with each other, and the others only with each
other. A mix stops the link before anything is written, naming the first
input and the first of the other model:

```
c4rlink: hello.c4o is LP64 (-mlp64) and stub.c4o is ILP64: a program's objects and libraries are all one model
```

The image (or the `-r` library) is the inputs' model, version 4 for LP64.

A shared library is an ordinary `-r` library (named `.c4s` by convention).
What `-l` records is a static global named `__c4_needed` whose value is the
data offset of the library's run-time path. It is a symbol rather than a new
section because every reader of `.c4r` already skips symbols it has no use
for. So a program linked with `-l` keeps its symbol table, and `-s` is
ignored for one. `c4rdump` lists what an image needs.

**LP64's libraries are in `lp64/` beside the ILP64 ones** while programs
move from one model to the other (plan-lp64 Q9: two copies of each
library). An LP64 program linked with `-l libc.c4s` needs
`/lib/lp64/libc.c4s` at run time; an ILP64 one needs `/lib/libc.c4s`, as
before. C4IX's `c99 -mlp64` (src/c4ix/user/cc.c) looks for `-lNAME` in
`/usr/local/lib/lp64`, `/usr/lib/lp64` and `/lib/lp64` before
`/usr/local/lib`, `/usr/lib` and `/lib` (after `-L`'s directories, as gcc
puts its multilib directories), and links `/lib/lp64/libc.c4s`; `cc
-mlp64 -l NAME` takes `/usr/lib/lp64/libNAME.c4l`. The 64-bit disk has
those copies of libc, libc4ix and libarc (plan-lp64 L5,
src/c4ix/libc/README.md, "Two copies"). A link's default model
searches exactly as before.

Objects come from `c4lc -c`, c4fc's `-c`, or plain c4cc (a prototype with
no body becomes a symbol reference). The multi-module images (C4IX, c4or1k,
c4mp, c4sc) are all built as `c4lc -c` per module and then `c4rlink`; for
C4IX and c4or1k the Makefile's `c4lc_compile_par` runs the compiles in
parallel.

Builds: `make c4rlink` (native), `make c4rlink32` (native, `-m32`),
`make c4rlink.c4r`, `make c4rlink32.c4r`. As an image it runs inside C4KE and
C4DOS and writes to their RAM filesystem or RAM disk, as c4cc does.

### c4rstrip

The same program as c4rlink. When `argv[0]` ends in `c4rstrip` it takes one
input, strips it, and writes over the input unless `-o` is given:

```
c4rstrip [-v] [-o outfile] [--] file.c4r
```

Builds: `make c4rstrip`, `make c4rstrip32`, `make c4rstrip.c4r` (a copy of
`c4rlink.c4r`).

### c4rdump

```
c4rdump [-aicdpsl] [--] file1.c4r [...fileN.c4r]
```

`-i` header info (the default, with the data model: ILP32, ILP64 or LP64),
`-c` disassembly, `-d` data, `-p` patches,
`-s` symbols, `-l` the source map (files, functions, rows), `-a` all of them.
`make c4rdump` builds it natively; it includes
`c4cc.c` for the instruction-name table.

## Hosts

- **Native** (`make c4cc`, `make c4cc32`): reads and writes host files.
- **Under c4m**: `./c4m load-c4r.c -- c4cc.c4r -S file.c` runs, but bare c4m
  has no way to write a file, so only the listing is useful there.
- **Inside C4KE and C4DOS**: writes to the RAM filesystem or RAM disk, as
  above. The C4DOS build disks carry `c4cc.c4r`, `cpp.c4r` and `c4rlink.c4r`
  and build C4KE with them; the C4IX disk builds C4IX with `c4sc.c4r`, the
  compiled c4lc (`IX.BAT`).
- **Plain c4** (`./c4 c4l.c x.c4r`): runs c4cc's *output* as long as it uses
  nothing above c4's `EXIT` opcode. A `switch` needs `JMPA`, so `c4l.c`
  refuses such an image and names the missing opcode; run it under c4m instead.
- **32-bit**: `c4cc32` and `c4cc32.c4r` produce images for c4bb and `c4m32`.

## Limits and known issues

- No preprocessor, `struct`, `union`, `typedef`, `unsigned`, `short`,
  `long long`, or `do`/`while`. Use c4lc for those. `long` is `int` (above),
  as in c4lc's ILP64 and ILP32, not LP64's 8-byte long beside a 4-byte int:
  c4cc has the one word.
- `switch` is limited to 256 cases and a value range under 4096 (it is always
  a jump table).
- A bare function name used as a value (without `&`) emits a wrong load; write
  `&fn`. Found by c4lc's differential tests ([c4lc-design.md](../../docs/c4lc-design.md) L3).
- `-pie` is parsed but broken: the parser matches the `p` and then rejects the
  following `i` as an unknown option.

## Docs

- [internals.md](../../docs/internals.md) Part 5 describes c4cc's design.
- [compiler-on-the-board.md](../../docs/compiler-on-the-board.md): c4cc on
  c4bb, response files, measured costs.
- [c4lc-design.md](../../docs/c4lc-design.md) §5.1 lists c4cc bugs that c4lc
  deliberately does not reproduce.
