# The code engine

The Code Explorer's data in a database of our own, behind a small JSON
API, served by C4IX machines on the C4 hypervisor. The plan is
`~/gate/plans/plan-codeengine.md` (helios), and the findings it rests on
are in `codeengine-investigation.md` beside it.

**Where it stands** (2026-12-20):
- **M1.1** is built: this format, the host importer
  (`tools/ce/ce-import.mjs`) and the checker (`tools/ce/ce-check.mjs`),
  with `make test-ce-import`.
- **M1.2** is built: **cedb** in C4IX (`/bin/cedb`, `src/c4ix/ce/`), which
  answers requests about a store in JSON, with `make test-ce-db`.
- **M1.3** is built: **c4sp in C4IX** (`/bin/c4sp` on the 64-bit disk),
  string escapes in c4sp's reader, and the builtins ceapi needs: `io:`,
  `net:` and `json:` (docs/c4sp-design.md 5 and 7), with
  `make test-ce-lisp`.
- **M1.4** is built: **ceapi** (`src/c4ix/ce/api.lisp`), the JSON API,
  run by c4sp, tested by test-ce-lisp (its routes) and test-ce-db (against
  cedb, on this host and in C4IX).
- **M1.5** is built: **httpd's upstreams** (`httpd -A`), which pass a
  path's requests to a program through pipes or TCP, with
  `make test-c4ix-apidispatch`.
- **M1.6** is built: **the page** (`src/c4ix/ce/www`, at `/ce/`), **`ce`**,
  which runs cedb and an httpd for the page and the API, and the **`ce`
  component** of the 64-bit installer, with `make test-codeengine`. That is
  M1, one 64-bit machine with all three.
- **M2.1** is built: **ceimport**, the importer in C (`/bin/ceimport`,
  `ce import`), which writes in C4IX the snapshot the host importer
  writes, byte for byte, with `make test-ce-importc`.
- **M2.2** is built: **build 2**, the 32-bit disk's programs, beside build
  1 in one store. test-codeengine imports it in the machine with `ce
  import` and asks the API about both builds. The page's build picker
  chooses between them.
- **M2.3** is built: **roles**. `ce on --roles db` runs cedb alone, and
  `ce on --roles api,web --cedb HOST:PORT` runs the page and ceapi asking
  that cedb. `make test-ce-hostnet` runs two machines on a cable.

- **M2.4** is built: the code engine on **c4pc's hypervisor**, as it
  will run there. Two 64-bit guests are made with `vm create ... bits=64`
  on the 64-bit hypervisor, installed with the `ce` component, and given
  the roles. They are reached through `vm forward`. `make test-c4pc-ce`.
- **R1** is built: **a deployment checked from this host**
  (`tools/ce/ce-remote-check.mjs`): the page and every request of the quick
  list asked at its address, each answer the oracle's, with `make
  test-ce-remote`. "Deploying" is the recipe for a lasting hypervisor,
  first done on 2026-12-26.

- **plan-cegcc C1 and C2** are built: **builds by compiler**, to compare
  what two compilers make of the same sources ("Comparing compilers",
  below). C1: `tools/ce/ce-corpus.sh` (`make ce-corpus`) compiles a corpus
  once per compiler configuration and imports each as a build of one set;
  build.txt's `compiler`, `cflags`, `set` and `skipped`; `--skip`,
  `--drop` and the host's `--gc`, in both importers. C2: cedb's `MATCH`,
  `CMP` and `OPS`. Until gcc writes source maps (plan-cegcc C0) the sets
  are c4lc's alone.
- **plan-cegcc C3** is built: **the page compares two builds** ("The
  page", "Comparing"), checked in Node by `tools/ce/ce-page.mjs`.

M3 comes next (plan-cedist.md beside the plan): several API machines,
and the libjs page's hypervisor.

## The parts

```
 browser --HTTP--> httpd --/api/, CE1 frames--> ceapi (c4sp, api.lisp) --CE1, TCP--> cedb --> backend (CES1)
```

- **The store.** Builds of compiled images, each written once and never
  changed, in **CES1**, the format below. It lives in `/var/ce/db`.
- **cedb.** It answers CE1 requests from a store. It is a protocol and
  JSON layer over a **backend interface**. CES1 is the first backend, and
  another database (SQLite, or the build-tracking database to come) is
  another backend behind the same interface.
- **ceapi.** The JSON API, in Lisp, run by c4sp (below).
- **httpd.** It serves the page and passes `/api/` on, over pipes or TCP.

`ce on` joins them up on one machine (below, "ce").

## Importing a build

```
node tools/ce/ce-import.mjs --images .c4pc/disk64 --db DB --id 1 --skip-games
node tools/ce/ce-check.mjs DB --images .c4pc/disk64
```

**What the importer reads.** It reads every `.c4r`, `.c4s` and `.c4l`
below `--images` with `libjs/c4r.js`, the static explorer's reader, so a
build says what the explorer shows. Each source file a map names is read
from `--src`, the tree (default `.`), and stored only if its CRC-32 is the
map's.

**A source outside the tree** (an absolute path in a map, such as gcc's
libgcc built elsewhere) is stored as missing, and ce-check allows that;
a missing source of the tree still fails it.

**What it skips, always with a line:**
- an image with no source map;
- an image that cannot be read.

**What it refuses.** These are refused unless `--skip-games` is given,
and then each is skipped with a line:
- an image whose map names a path under `games/`;
- a private game's image (registered Blood and ROTT, by name).

**`--games`** imports the games too, and build.txt says `games: yes`. A
private game's image is still skipped, with a line, so a games folder can
be given whole. `--games` and `--skip-games` together are refused.
ce-check allows `games/` paths only in a build whose build.txt says
`games: yes`. Nothing private is allowed in any build.

No private game's data is ever stored.

**`--label TEXT`** says what the build is, for people: build.txt's
`label` line, which the page's build picker shows ("32-bit programs").
It is 1 to 80 printable ASCII characters.

**Laid out by source** (`tools/ce/ce-stage.mjs OUT DIR...`). An image's
path in the store is its path below `--images`. ce-stage links (or
copies) every image below each DIR to `OUT/GROUP/NAME`, so that the page's
image picker shows a tree:
- `games/X` if the image's map names a file under `games/X/`;
- else `ports/X`, `third_party/X` or `src/X`, from its map's first file;
- `lib` for a library (`.c4s`, `.c4l`);
- `other` when the map names no file.

The 32-bit programs and every game, as on the lasting hypervisor
(2026-12-26). One build of all the games needed more than node's default
heap and a 3 GB cap, so the games are two builds:

```
node tools/ce/ce-stage.mjs STAGE src/c4bb/images/disk src/c4bb/images/games
# STAGE/games/* to G/ (c4ix-* names: C4IX's) and D/ (C4DOS's); the rest to P/
node tools/ce/ce-import.mjs --images P --db DB --id 2 --label '32-bit programs'
node tools/ce/ce-import.mjs --images G --db DB --id 3 --games --label "C4IX's games (32-bit)"
node tools/ce/ce-import.mjs --images D --db DB --id 4 --games --label "C4DOS's games"
```

**Build ids** are given (`--id`) and never reused. A build already in
`MANIFEST` is refused.

**What compiled it** (plan-cegcc, "Comparing compilers"):
- `--compiler TEXT` and `--cflags TEXT` (1 to 80 printable ASCII
  characters each) are build.txt's `compiler` and `cflags`;
- `--set NAME` (1 to 40 of `A-Z a-z 0-9 . _ -`) is its `set`: the builds of
  one corpus run, which the page compares;
- `--skipped TEXT`, given once for each image left out before the import
  (each 1 to 200 printable characters, no `;`), is one `skipped` line,
  `A; B; ...`, at most 2,000 characters;
- `--skip PATH` leaves out the image at PATH below `--images`, with a
  line. A PATH that is no image there is refused.

**Taking a build out.** `--drop N --db DB` rewrites MANIFEST without
build N, under the store's lock; its directory stays until `--gc --db DB`
removes every directory no manifest line names. N is never used again.

**What `build.txt` records.** The tree's git commit and its time,
`.img_g` and the word sizes, and `label`, `games`, `compiler`, `cflags`,
`set` and `skipped` when given, in that order. Nothing reads a clock, so the same images
and tree always give the same bytes.

### In C4IX: ceimport

```
ceimport --images DIR --db DB --id N [--src TREE] [--skip-games | --games]
         [--label TEXT] [--rev REV] [--made TIME] [--img-g FLAG]
         [--compiler TEXT] [--cflags TEXT] [--set NAME] [--skipped TEXT]...
         [--skip PATH]... [-q]
ceimport --drop N --db DB
ceimport --gc --db DB
ce import --images DIR --id N ...      (ceimport --db /var/ce/db ...)
```

`/bin/ceimport` (`src/c4ix/ce/ceimport.c`, on the 64-bit disk) is the
host importer in C. It reads, analyses and stores as `c4r.js` and
`ce-tables.mjs` do, in the same order and with the same ids. Given the
same images, sources, flags, `--rev`, `--made` and `--img-g`, it writes the same
files byte for byte. Only `build.txt`'s `source` line (the directory
given) and `tool` line (`ceimport 1`) differ.
- **`--src`** defaults to `/usr`, where the root archive keeps the repo's
  files. Ports' sources are not there, so a build made from `/usr` has
  them missing.
- **C4IX has no git.** `rev` and `made` are `unknown` unless given;
  `img_g` is `TREE/.img_g`'s.
- **Memory and time.** It holds the build's tables and text in memory, as
  the bytes they are written as, and reads one image at a time. The 64-bit
  disk's programs (96 images, 134 MB of snapshot) take about a minute in a
  256 MB machine at 200 MHz (test-ce-importc).
- **The lock** is `DB/LOCK`, a directory it makes. If an importer was
  stopped mid-write, remove it by hand.
- **`--gc`** removes the build directories under `snap/` that no manifest
  line names.
- **`ce import`** mounts the store's disk first, if ce.conf names one.
  cedb sees the new build at its next request.
- **64-bit C4IX only.**

## A store

```
DB/MANIFEST          "CES1", then a line per live build: "build ID snap/ID"
DB/LOCK              fcntl write lock, held by an importer in C4IX for its whole write
DB/LOCK.host         the host importer's lock (created exclusively, removed at the end)
DB/snap/ID/          one build
    build.txt        id, rev, made, img_g, bits, source, tool, images: "key: value" lines
    images.rec  files.rec  imgfiles.rec  funcs.rec  syms.rec  rows.rec  refs.rec  patch.rec  locals.rec
    rows-line.idx  refs-to.idx  names.idx
    str.dat  text.dat  lines.idx
    img/NNNN.c4r     each image, whole, byte for byte (NNNN its id)
```

**Writing a build:**
1. Take the lock.
2. Write `snap/ID.tmp/`, fsyncing each file.
3. Rename it to `snap/ID`.
4. Write `MANIFEST.tmp`, fsync it, and rename it over `MANIFEST`.

A directory the manifest does not name is not a build. It is what is
left of a write that was cut short, and readers ignore it.

## The files

Every file but `build.txt` and the images starts with a 32-byte header,
eight little-endian u32 words:

| bytes | field |
|---|---|
| 0-3 | `CES1` |
| 4-7 | tag (4 letters) |
| 8 | version (1) |
| 12 | bytes per item |
| 16 | items |
| 20 | CRC-32 (IEEE, as libarc's) of the payload, the bytes after the header |
| 24 | fields per record (0 for blobs) |
| 28 | 0 |

The payload is exactly items × bytes per item.

**Every number is a u32**, read byte by byte, little-endian. So a store
reads the same on 32- and 64-bit C4IX and in Node. `NONE` is
`0xffffffff`. Signed values (a patch's type, a symbol's value) are stored
as their two's-complement bits. A 64-bit symbol value is split into
`value` and `valuehi`.

**Strings.** `str.dat` holds every name and path of the build, each once,
NUL-ended, **sorted by their bytes**. A string is its byte offset there,
so comparing offsets compares names, and offset 0 is the empty string.

### Records

Each record is its fields in this order, 4 bytes each. **An id is the
record's position in its file**, and each file is sorted by the key
shown. So ids follow from the build alone, and any backend that sorts the
same way gives the same ids.

| file (tag) | fields | sorted by |
|---|---|---|
| images.rec (IMGS) | id, path, size, crc, bits, code, data, memsz, entry, func0, nfunc, row0, nrow, sym0, nsym, ref0, nref, patch0, npatch, nfiles | path bytes |
| files.rec (FILE) | id, path, size, crc, flags, text, textlen, line0, nlines | (path bytes, crc) |
| imgfiles.rec (IMGF) | image, file | (image, file) |
| funcs.rec (FUNC) | id, image, start, words, name, file, line, endline, flags, nth | (image, start) |
| syms.rec (SYMS) | id, image, name, cls, attrs, type, value, valuehi | (image, name, valuehi, value, cls, attrs, type) |
| rows.rec (ROWS) | image, off, file, line | (image, off, file, line) |
| refs.rec (REFS) | image, from, fromsym, at, kind, target, delta | (image, from, fromsym, at, kind, target, delta) |
| patch.rec (PTCH) | image, addr, type, val | (image, addr, type, val) |
| locals.rec (LOCL) | func, name, bpoff, type | (func, bpoff); reserved for the debugger's D10 `SVAR`, empty until then |

**images.** One per image.
- `size` and `crc` are the file's.
- `code` is in words; `data` and `memsz` are in bytes.
- `func0`/`nfunc`, `row0`/`nrow`, `sym0`/`nsym`, `ref0`/`nref` and `patch0`/`npatch` are the image's run in each table.
- `nfiles` counts its entries in imgfiles.

**files.** One per (path, CRC) any map names.
- `flags`:
  - 1: text stored;
  - 2: a compiler pseudo-file (`<c4lc softfp>`);
  - 4: not in the tree;
  - 8: changed since it was compiled.

  Its text is stored only when the CRC is the map's.
- `text`/`textlen` are its bytes in `text.dat`.
- `line0`/`nlines` are its line starts in `lines.idx`: u32 offsets from the file's first byte.

**funcs.** analyse's functions (libjs/c4r.js):
- the symbol table's;
- the map's helpers;
- any body an `ENT` starts;
- the entry and `<filler>`.

`start` and `words` are in code words.
- `file` and `line` are the map's for the function, else the first row with a line.
- `endline` is the last line of that file among the function's rows.
- `flags`:
  - 1: made by the compiler (no symbol);
  - 2: static;
  - 4: in the map's function table.
- `nth` is which of several same-named functions in one image (from 1), or 0 if the name is unique there.

**rows.** The source map's rows: the code from `off` to the next row's offset came from `file`:`line`. Line 0 means compiler-made code.

**refs.** Each operand that names something, and each pointer in initialised data:

| kind | from | target | delta |
|---|---|---|---|
| 1 call | the function at `at` | function id | 0 |
| 2 taken (a function's address) | " | function id | 0 |
| 3 global | " | symbol id | offset into it |
| 4 string | " | data offset | 0 |
| 5 extern | " | name (string offset) | the patch's value |
| 6 data (other data) | " | data offset | 0 |
| 7 code (into a function, not at its start) | " | function id or NONE | offset from its start |
| 8 dfunc | `fromsym`: the global holding the pointer (`from` is NONE); `at` its data address | function id | offset from its start |
| 9 ddata | " | data offset | 0 |
| 10 dextern | " | name | 0 |
| 11 stub (a call c4rlink left out) | the function at `at` | the name it called (string offset) | 0 |

A branch inside a function is not a reference. Kind 11 is at the `ADJ 0`
or `IMM k` a call to an empty function became when c4rlink left it out
(the image's STUB chunk, docs/c4-explorer.md 2.7): the callee usually
went too, so it is named, not a function id.

**patch.** The image's patch table, so that code decoded on request can name its operands as `insnText` does.

### Indexes

| file (tag) | entries | order |
|---|---|---|
| rows-line.idx (RLIX) | a row's position | rows by (file, line, image, off): a source line to its code |
| refs-to.idx (RTIX) | a reference's position | refs by (kind, target, image, from, fromsym, at): who refers to something |
| names.idx (NAME) | name (string offset), what = kind << 28 \| id | (name, what); kinds: 1 image (its path), 2 file (its path), 3 function, 4 global |

### Blobs

| file (tag) | items |
|---|---|
| str.dat (STRS) | bytes: the strings |
| text.dat (TEXT) | bytes: the files' text, in file order |
| lines.idx (LINE) | u32: each file's line starts, in file order |

## cedb

```
cedb on [OPTIONS]      serve now and at every boot (its line in /etc/rc)
cedb off               stop, and not at boot
cedb                   whether it is on, and running
cedb -d|-f [OPTIONS]   serve in the background, or the foreground
cedb -1 [OPTIONS] REQUEST...   each request answered on standard output
cedb -1 [OPTIONS] -            each line of standard input a request, answered so
cedb load N, cedb drop N       a build copied into PostgreSQL, taken out (below, "PostgreSQL")
OPTIONS: -p PORT (7070)  -D DIR (the store, /var/ce/db)  -b ces1|pg (ces1)  -c KB (block cache, 4096)
         PostgreSQL's (-b pg, load, drop): -P HOST:PORT (127.0.0.1:5432)  -U USER (cedb)  -B DATABASE (ce)
```

It is off until turned on, as c4exporter and sshd are. It serves anyone
who reaches the port what the store holds, so keep it on a network you
trust.

### CE1

```
request:   VERB SP key=value SP ... LF        (values %-escaped)
answer:    STATUS SP LENGTH LF  then LENGTH bytes of JSON
```

- A connection carries one request after another. cedb serves up to 16
  connections at once, a request at a time.
- STATUS is HTTP's:
  - 200;
  - 400 for a request it cannot take (an unknown verb or key, a number
    that is not one, `count` over 500, a line over 4096 bytes, which also
    ends the connection);
  - 404 for a build, image, file or function there is not;
  - 500 for a store it cannot read, or an answer over 8 MB.
- An error's body is `{"error": "..."}`.
- `build=N` picks a live build; the default is the newest.
- Lists take `start` (0) and `count` (50, at most 500), and give `total`.
- `q` filters names: `^abc` a prefix, otherwise a part anywhere.
- A field that is `NONE` in the store is `null`.

### The requests

| request | answer |
|---|---|
| `PING` | `{cedb, backend, build}`: the newest build |
| `BUILDS` | `{builds: [{id, ...build.txt's keys as strings}]}` |
| `IMAGES [q]` | `{build, total, start, items: [{id, path, size, crc, bits, code, data, memsz, entry, funcs, rows, syms, refs, patches, files}]}` |
| `FILES image=` | `{build, image, items: [{id, path, size, crc, flags, lines}]}` |
| `FUNCS image= [q] [sort=addr\|name\|size]` | `{build, image, total, start, items: [FUNC]}`; FUNC is `{id, name, start, words, file, line, endline, flags, nth}`. The orders are by id, by name, and biggest first; ties go by id |
| `FUNC id= [start] [count]` | FUNC with `build`, `image`, `insns: [{off, op, text, kind, target, delta[, name] \| label}]` and `rows: [{off, file, line}]`. With `start` or `count`, a page of the listing: `count` instructions (50, at most 500) from the `start`th, with `total` (all its instructions) and `first` (the page's first, as `start` asked: the function's own `start` is its code's), and the rows from the page's first instruction to the next page's |
| `SOURCE file= [start=1] [count=500]` | `{build, file, path, lines, start, text: [...]}`: lines from 1, without their newlines. 404 if the text was not stored |
| `LINE file= line= [image=]` | `{build, file, line, items: [{image, func, from, to}]}`: each row of that line, from its offset to the next row's |
| `AT image= off=` | `{build, image, off, func, row: {off, file, line}}`: the function and the row at a code offset |
| `REFS func=` | `{build, func, out: [REF], in: [REF]}`. `out` is the function's own references. `in` is calls, then addresses taken, then jumps into it, then pointers to it in data. REF is `{image, from, fromsym, at, kind, target, delta}` |
| `XREF kind= target=` | `{build, kind, target, total, start, items: [REF]}`, in refs-to.idx's order |
| `SEARCH [q] [kind=image\|file\|func\|global]` | `{build, total, start, items: [{kind, id, name}]}`, in names.idx's order |
| `STATS func=` | `{build, func, lines: [{file, line, insns}]}`: each source line's instructions in the function |
| `STATS image=` | `{build, image, funcs: [{func, insns}]}` |
| `MATCH image= other=` | `{build, image, other, match}`: the image of the same path in build `other`, or `null` |
| `MATCH func= other=` | `{build, func, other, image, items: [FUNC]}`: build `other`'s functions with the function's key in the image of its image's path (`image`, or `null` and no items) |
| `CMP image= other= [start] [count]` | `{build, image, other, oimage, a: SUM, b: SUM, total, start, items: [{name, file, a: [F], b: [F]}]}`: the image beside the one of its path in build `other` (404 if there is none), function by function. SUM is `{code, data, memsz, funcs, insns}`; F is `{id, name, words, insns}`. An item is a key, `name` its base name and `file` its source's path (`null` for none), with each build's functions of that key (none, one, or several: clones); items in key order, a page of `count` (50, at most 500) from the `start`th |
| `OPS func=` | `{build, func, ops: [{op, n}]}`: its instructions counted by opcode (`.word` a word that is not code), the most first, ties by name |

**Keys** (MATCH and CMP). A function's key is its name up to its first
dot, then its source file's path: so gcc's clones (`f.constprop.0`,
`f.isra.0`, `f.part.0`, `f.cold`) are `f`'s, and two statics of one name
in two files are two keys. Functions with no file (`<udiv>`, `<filler>`)
share the empty path. Instructions are counted as `STATS image=` counts
them. cedb keeps the last `CMP`'s two images' functions, so the next page
of the same comparison decodes nothing again.

**FUNC's listing.** Instructions are decoded from the image kept in the
build (`src/c4ix/ce/c4rx.c`). Decoding starts at the function's first
word, as `analyse` in libjs/c4r.js does. An operand cut off at the
function's end is a `.word`, and so is all of `<filler>`.

`text` is the line as c4r.js's `insnText` writes it (`JSR  printf`,
`IMM  &main+4`, `BZ   L2`, `LEA  [bp-3]`). A plain number (an `IMM` of a
constant, or a `.word`) is the whole word, signed: `IMM  4294967296` for
2^32. What an operand names comes from the store:
- the function's references give `kind`, `target` and `delta`, and for
  a call c4rlink left out (kind 11) `name`, the function it called: the
  page says "call to empty I_StartFrame removed by c4rlink" there, not
  "drop 0 argument words";
- a branch inside the function gives `label`, the code offset its patch
  holds;
- a string literal's text is read from the image's data.

The opcodes are the machine's own (`src/c4ix/ce/ce_ops.h`, written by
`tools/ce/ce-ops.mjs` from devices.js and c4m.js).

## ceapi

```
c4sp api.lisp          CE1 requests on standard input, their answers on standard output
CEDB=HOST:PORT         where cedb is (127.0.0.1:7070)
```

`src/c4ix/ce/api.lisp`, which the `ce` component installs as
`/var/ce/lib/api.lisp`. httpd passes `/api/` requests on to it as CE1
lines (M1.5):

```
request:   GET SP PATH[?QUERY] LF
answer:    STATUS SP LENGTH LF  then LENGTH bytes of JSON
```

- **The endpoints are cedb's requests.** `/api/NAME` is the request NAME
  in upper case, and the query's parameters are its keys:
  `/api/funcs?image=3&q=main` asks cedb `FUNCS image=3 q=main`. cedb's
  answer, status and JSON, is passed on as it is, so the endpoints are
  the table under "The requests", and so are their errors.
- **The endpoints:** `ping`, `builds`, `images`, `files`, `funcs`,
  `func`, `source`, `line`, `at`, `refs`, `xref`, `search`, `stats`,
  `match`, `cmp` and `ops`.
  `/api` and `/api/` answer `{"api":1,"endpoints":[...]}`.
- **A value** keeps its %-escapes, and a `+` is a space (`%20`).
- **What ceapi answers itself:**
  - 404 for another path;
  - 405 for a method that is not GET;
  - 400 for a parameter that is not `key=value`, a key that is not
    `a`-`z`, or a value holding a space or a control byte;
  - 502 when cedb is not answering.
- **One connection to cedb** is kept from request to request. If it ends,
  the request is asked again on a new one.
- **Its cost**, measured by test-ce-db in 64-bit C4IX (2026-12-20,
  ceapi and cedb together, per request):
  - `/api/funcs`, a page of 50 functions: 18 M cycles (about 0.1 s at
    200 MHz);
  - `/api/func` of the largest function: 1,025 M cycles. Its answer is
    2.4 MB of JSON, about 420 cycles a byte from end to end: cedb's
    decoding, the loopback TCP, and c4sp's copies;
  - c4sp starting with api.lisp: 14 M cycles, once per process.

  All the JSON is cedb's, so ceapi only routes. The page asks for a
  function's listing 500 instructions at a time (FUNC's `start` and
  `count`).

## httpd's upstreams

```
httpd -A PREFIX=pipe:PROG[,ARG...][*N]   N copies of PROG (1): requests on their standard input
httpd -A PREFIX=tcp:HOST:PORT[*N]        N connections to HOST:PORT (1), made when wanted
httpd -Q N                               N requests waiting for each PREFIX at most (32)
```

- **What is passed on.** A request whose path begins PREFIX, or is
  PREFIX without its last `/`, goes to an upstream as a CE1 line: `GET`,
  the path and query as they came, and a newline. The upstream answers
  `STATUS LENGTH [TYPE]` and a newline, then LENGTH bytes; TYPE is
  `application/json` if not given. httpd sends it on with its own head and
  a length, so the client's connection may be kept.
- **One request at a time** for each upstream. The oldest waiting goes to
  the next one free. Past `-Q`, a request gets 503.
- **Pipes.** Each child is started with httpd, and again when it ends: at
  once if it ran a second or more, else a second after it started.
- **TCP.** A connection is made when a request wants it, and kept. One
  that will not connect is let be for 5 s.
- **Failures**, as JSON (`{"error": "..."}`):
  - 502: no upstream can be reached, or it ended before answering;
  - 504: nothing waited 5 s for an upstream, or an upstream 5 s without
    beginning its answer. That upstream is let go: a pipe's child is
    killed, and started again.
  - Only GET is passed on: HEAD and the rest get 405.
- **fds.** Each upstream takes two of httpd's fds, so httpd takes two
  fewer connections at once for each. Its first line says how many:
  `httpd: serving DIR on TCP port P, N connections at once`.
- Children are started as `www`, as httpd runs, and inherit none of
  httpd's own fds.

## ce

```
ce                         whether it is on and running, and the store's builds
ce init                    /var/ce's directories, ce.conf, an empty store, /var/www/ce -> /var/ce/www
ce on [--disk hdN] [-p PORT] [--roles db,api,web] [--cedb HOST:PORT] [--backend ces1|pg] [--pg HOST:PORT]
                           started now and at every boot
ce off                     stopped, and not at boot
ce start | stop            now only (ce start is /etc/rc's line)
ce import ARGS             ceimport --db /var/ce/db ARGS (above)
ce pg                      PostgreSQL's state (below, "PostgreSQL")
ce pg init                 this machine's PostgreSQL made ready for the code engine
ce pg start | stop         PostgreSQL now
ce pg load [N...]          the store's builds into PostgreSQL (cedb load)
```

`/bin/ce` (`src/c4ix/ce/ce.c`, on the 64-bit disk) runs the code engine
on one machine (M1):
- **`ce start`** mounts the store's disk at `/var/ce/db`, if ce.conf names
  one, and runs `ce init`'s steps quietly. Then it starts cedb
  (`cedb -d -c CACHE`) and an httpd of its own:
  `httpd -q -p PORT -A /api/=pipe:/bin/c4sp,/var/ce/lib/api.lisp /var/www`.
  That httpd serves `/var/www` as the plain one does, `/ce/` (the page,
  through `/var/www/ce`) and `/api/`. Each server is seen running before
  ce goes on, and started again for up to 8 s if it stopped at once: a
  cedb or httpd that `ce on` has just stopped (the ones `/etc/rc` started)
  may hold its port a moment after it is gone, and `cedb -d` says it
  serves before its task has the port.
- **`ce on`** writes `/etc/rc`'s line, `ce start`, and takes out cedb's
  and httpd's own lines, since ce starts both; the httpd line it took is
  kept in ce.conf. It stops the httpd that line started, and starts its own:
  it stops every task named httpd, so an httpd started by hand on another
  port stops too. It reads `/etc/rc` whole, whatever its size, and leaves it
  as it is if it cannot.
- **`ce off`** stops both, takes its line out, and puts httpd's line back
  (for the next boot).
- **`ce import`** runs ceimport into `/var/ce/db` (above, "In C4IX"),
  the store's disk mounted first. A store imported on the host
  (`tools/ce/ce-import.mjs`) can still be copied to `/var/ce/db`, or put
  on a disk that `--disk` mounts.

**Roles.** A machine runs any of three:
- **db**: cedb and the store, with the store's disk mounted;
- **api**: ceapi, as httpd's `/api/` upstream;
- **web**: the page, httpd serving `/var/www`.

`ce on --roles LIST` picks them (comma-separated); all three is the
default. ceapi asks the cedb at `--cedb HOST:PORT`, or this machine's
(127.0.0.1:7070). A machine without db must be given `--cedb`. ce hands
the address to httpd's children as `CEDB` in their environment. A name is
looked for as `uresolve` looks: a machine on the cable or switch (`vmN`,
or its name on the hypervisor's switch), then DNS. A db-only machine's
`/etc/rc` keeps any `httpd` line it had; only machines that run httpd have
ce take it out. While the cedb is down, ceapi answers 502. It connects
again at the next request once cedb is back.

`/var/ce/ce.conf` is `key = value` lines: `port` (httpd's, 80), `cache`
(cedb's block cache in KB, 4096), `disk` (`hdN`, or empty for the store
on `/`'s own disk), `httpd` (the line ce on took out), `roles`
(`db,api,web`), `cedb` (`HOST:PORT`, or empty for this machine's), `backend`
(`ces1`, or `pg`: cedb answers from PostgreSQL) and `pg` (PostgreSQL's
`HOST:PORT`, 127.0.0.1:5432). cedb's pid is `/tmp/cedb.pid`, its own
(`/tmp/cedb-PORT.pid` for one on another port); ce's httpd's is `/tmp/ce-httpd.pid`.

**Installed.** `ce` is a component of the 64-bit installer (`group:
services`, `word: 64`, `paths: /bin/ce /bin/ceimport /var/ce/`, depending on `httpd`
and `devel`, which has `/bin/c4sp`), and `services=ce` writes `ce start`
in `/etc/rc`. With `ce` on, the installer writes no `httpd` line, as ce's
httpd serves `/var/www`. The store starts empty: `ce start` makes
`/var/ce/db/MANIFEST` with no builds, and `/api/builds` says so.

**On the disk.** disk64.sh copies the page to `/var/ce/www` and api.lisp
to `/var/ce/lib` (the manifest's `#@ce`, which the 32-bit disk leaves a
comment). The manifest cannot make a symbolic link, so `ce init` (and `ce
start`) makes `/var/www/ce`.

### On the hypervisor

The 64-bit system's machines are the 64-bit hypervisor's
(docs/c4pc-hypervisor.md, "The 64-bit hypervisor": GRUB's "C4IX 64-bit:
C4PC hypervisor" entry, c4pcw64.elf `--hv`). On it, at VM 0:

```
vm create db 256 1024 c4ix-text bits=64     # bits=64 is its own word there, and may be left out
vm up db                                    # then in db: c4si -a with components=base ce, services=ce
                                            # (a guest copies the running system); its vm.cfg: boot -,
                                            # args --root hd0p1; vm up db again, from its disk
vm forward tcp 8080 web:80                  # the page and the API from outside, through VM 0
```

In db, `ce on --roles db` and the store in `/var/ce/db`: `ce import`, or a
store's tar sent over the switch (test-c4pc-ce: `nc -l 9000 >
/var/ce/s.tar` there, `cat store.tar | nc db 9000` at VM 0, then `tar x -C
/var/ce/db`). In web, `ce on --roles api,web --cedb db:7070`: db by its
name on the hypervisor's switch. Both start so again at their next boot
(`/etc/rc`'s `ce start`, ce.conf's roles). That is test-c4pc-ce's way; a
lasting install, step by step, is "Deploying" below.

## The page

`src/c4ix/ce/www`: `index.html`, `ce.js`, `ce-lib.js` and `ce.css`,
served at `/ce/`, on `/api/` of the same server (or `?api=URL`). It shows
what libjs's Code Explorer (`libjs/web/explore.html`) shows, from the API
alone:
- **a build and an image** (`/api/builds`, `/api/images`). The build
  picker shows each build's compiler and flags, word and set
  (build.txt's `compiler`, `cflags`, `bits`, `set`), or for a build that
  does not say what compiled it its label, commit, word and whether it
  has games (`label`, `rev`, `games`). The image picker is a tree of the
  build's folders, as `tools/ce/ce-stage.mjs` lays them out (games/duke3d,
  ports/vim, src/c4ix, lib, ...). A folder clicked opens or shuts and
  the picker stays open; only an image clicked, or a click outside it,
  shuts it. Its filter keeps the images whose paths have each of its
  words. Up and Down move along the rows; Enter or Space on a folder opens
  or shuts it (Right opens, Left shuts), Enter on an image picks it and
  shuts the picker, and Escape shuts it. A build with no folders is one
  list;
- **the image's functions** (all of them, 500 a request, then filtered and
  sorted in the page), **its source files**, and **a search** of the
  build's names (`/api/search`): functions, globals, files and images;
- **a function's code** (`/api/func`, 500 instructions a request, more as
  it scrolls), each operand that names something a link: calls and
  addresses to their functions, a jump into one to its place, globals to
  who uses them (`/api/xref`), branches to their labels. A string is its
  text, an extern is said to be unresolved, and a source line's rows are
  coloured bands with the line itself as a heading, as `objdump -S` has
  it;
- **its source** beside it (`/api/source`, `/api/stats`: each line's
  instructions counted), a line's number a link to the code it made
  (`/api/line`), here or in the function it is in, and the names of the
  image's functions links;
- **its references** (`/api/refs`): who calls it and from where, pointers
  to it in data, what it calls, the globals and strings it uses;
- **go to** a name or a code offset (`/api/at`), back and forward
  (Alt+Left, Alt+Right), and the place in the address (`#b=&i=&f=&at=`,
  and `&c=` the build compared with).

**Comparing** (plan-cegcc C3). "compare with" in the bar puts another
build's code for the same function beside this one's: build A is the
build picker's, build B the second picker's. That picker lists the builds
with an image of this one's path (`/api/match image=`), A's set's first
(build.txt's `set`), each by its compiler and flags (`compiler`, `cflags`)
or its label.
- **Side by side.** The code pane has a second column, B's function
  (`/api/match func=`: the same name up to its first dot, in the same source
  file), its whole listing, and its words and instructions against A's. A
  clone (`sq.constprop.0`) is another of B's for the same function, and a
  link in B's head. B's calls are links to A's function of that name.
- **Lines.** B's rows are put on A's files by path, so a source line clicked,
  or an instruction, marks its code in both columns, and the source's
  gutter counts each line's instructions in A and in B (`/api/stats`), the
  bigger marked.
- **The compare tab** (in the side pane): **the image's functions**
  (`/api/cmp`): A's and B's words, B - A and its percent, with the image's
  totals. The table can be sorted by its heads and filtered: all, in both,
  only in A, only in B, with clones, a name. Library code is hidden unless
  asked for: no source file, a `<...>` pseudo-file, libc's, the headers'
  and libgcc's trees. **Opcodes** (`/api/ops`): the function's instructions
  counted by opcode in both. **Diff**: the two listings line by line, with
  labels and operands but no offsets (`L1`, `L2` are numbered by offset in
  each), the longest common run kept.

`ce-lib.js` makes the HTML and nothing else, so `tools/ce/ce-page.mjs`
checks it in Node (test-ce-lisp). How it looks is checked by hand, in a
browser.

## Deploying

The code engine on a lasting C4PC hypervisor, as two guests: **db** (cedb
and the store) and **web** (httpd, the page and ceapi). It is the
counterpart of test-c4pc-ce for a real install; the table at the end says
what that test does that an install should not. It was first done on
2026-12-26 on an installed, bridged 64-bit hypervisor, with c4pc
e4060f2c's store (one build, 106 images, 150 MB). The section gives that
run's times.

```
 LAN ── PC_ADDR:8081 ──> VM 0's router (vm forward) ──> web:80   httpd: /ce/ (the page), /api/ (ceapi, c4sp)
                                                          │
                                                          │ CE1 over TCP, "db:7070" by name on the switch
                                                          v
                                                        db:7070  cedb + the store, /var/ce/db
 hvweb stays on 8080.   Both guests: nat (the hypervisor's switch), 64-bit C4IX installed on a 2 GB sparse disk.
```

**What it needs.**
- **64-bit only.** VM 0 must run the 64-bit hypervisor (c4pcw64.elf
  `--hv`). The 32-bit system's archive has cedb but not ce, ceimport,
  ceapi or the page. An installed disk cannot change its word, since
  `c4si` refuses to upgrade across words. A 32-bit VM 0 is installed
  again from the CD's 64-bit entry.
- **The addresses.** `PC_ADDR` is where a `vm forward` arrives: the
  router's outside card, the `nic A.B.C.D/N` line of `vm forward`. On a
  NAT control that is also VM 0's own address. On a bridged control
  (`--control-bridge`; `vm info 0` says `netmode bridge`) VM 0 has an
  address of its own, `HV_ADDR`, where SSH and hvweb are, and `PC_ADDR`
  is a second address.
- **The build tree.** `BUILD` is a checkout of c4pc built at the commit of
  the ISO that VM 0 was installed from (`make .c4pc/disk64.tar`).

**1. The store**, made in the build tree by the host importer. `ce
import` in a guest gives the same bytes, but an installed guest has
neither the `.c4r` images nor the ports' sources.

```
cd BUILD
node tools/ce/ce-import.mjs --images .c4pc/disk64 --db STORE --id 1 --skip-games     # 14 s
node tools/ce/ce-check.mjs STORE --images .c4pc/disk64       # its rules, and c4r.js's view of each image
node tools/ce/ce-import.mjs --images src/c4bb/images/disk --db STORE --id 2 --skip-games   # optional: the 32-bit programs
tar --format=ustar -cf STORE.tar -C STORE MANIFEST snap      # 150 MB for build 1
```

- **Images and sources from the same tree.** A source changed after its
  image was compiled is stored without its text, and ce-check says
  "changed".
- **No games.** A private game's image is never stored, whatever the
  flags.
- **Make STORE under your home.** A small `/tmp` with a quota will not
  hold it.

**2. The two guests**, at VM 0's shell (its console, `vm attach 0`, or
SSH):

```
vm create db  256 2048 c4ix-text autostart
vm create web 384 2048 c4ix-text autostart
vm up db
vm up web
vm list                         # both running, their addresses on nat
```

- **The systems.** The first `vm create` copies them into `/vm/images`
  from VM 0's CD, unless they are there already (c4ix64.c4r and
  c4ix64.tar). An installed VM 0 often has them and no CD drive.
- **The disks and network.** Each guest gets a sparse 2 GB `disk0.img`,
  `net nat` and `autostart yes`, so vmd starts both at every boot of VM 0.
- **web's memory.** It gets 384 MB, not the test's 256, for a whole
  build's answers.

**Install C4IX onto each disk** with the unattended installer.
- **Typing at a console.** `vm send` types a line and says nothing back,
  and the typed line is not echoed. To read the answer, send `echo START ;
  LINE ; echo END` and read between the two markers, or watch `vm attach
  NAME` or Machines.
- **`vm log` shows only c4pc's own lines** on an installed VM 0 with its
  desktop. The hypervisor keeps each guest's console, its last 16 KB
  (C_LOG with A2 = id + 1, what `vm ssh` and Machines read), but no `vm`
  command prints it.
- **Wait for the archive.** A guest booted from its archive unpacks its
  root in the background ("unpacking ... as task 4"). `vm send NAME 'wait
  4'` waits for that task before `c4si`. sh's `wait N` waits for task N,
  not N seconds.

```
vm send db 'echo mode=install > /tmp/a'
vm send db 'echo disk=hd0 >> /tmp/a'
vm send db 'echo components=base ce ssh >> /tmp/a'
vm send db 'echo services=ce sshd >> /tmp/a'
vm send db 'echo hostname=db >> /tmp/a'
vm send db 'c4si -a /tmp/a --progress'      # ~25 s: "@done ... hd0", "@boots disk"
vm send db reboot                           # up from its own disk: "--root hd0p1"
```

Then the same for web, with `components=base ce`, `services=ce` and
`hostname=web`; both may be installed at once.
- **What `ce` brings.** It pulls in `httpd` and `devel`, which has
  `/bin/c4sp`.
- **db's `ssh`** is only there for copying the store in.
- **Swap** is the installer's default.

Afterwards `cat /vm/db/vm.cfg` says `boot -`, `args --root hd0p1`,
`autostart yes`.

**3. The store onto db**, by sftp through a forward that is there only
for the copy:

```
vm ssh db on -s                             # db's sshd, keys only, VM 0's keys given to it
vm ssh db add -u root 'ssh-ed25519 AAAA... you@build'    # the build machine's key
vm forward tcp 2222 db:22
# on the build machine (96 s for 150 MB):
#   sftp -P 2222 root@PC_ADDR, put STORE.tar /var/ce/s.tar
vm send db 'ce init ; tar x -C /var/ce/db /var/ce/s.tar > /dev/null ; rm /var/ce/s.tar ; cat /var/ce/db/MANIFEST'
vm forward -d tcp 2222                      # closed again
```

- **Check the copy.** Compare `crc32` (or the size) of the tar at both
  ends before the `tar x`. `MANIFEST` lists `build 1 snap/1`.
- **Without SSH, as the test does:** put the tar on VM 0, `vm send db
  'nc -l 9000 > /var/ce/s.tar'`, then `cat STORE.tar | nc db 9000` at VM
  0. nc checks nothing.

**4. The roles.** The install's `services=ce` runs `ce start` at boot
with all three roles. These pick each machine's and keep them (ce.conf,
`/etc/rc`):

```
vm send db  'ce on --roles db'                          # "cedb on port 7070 (roles db)"
vm send web 'ce on --roles api,web --cedb db:7070'      # "... asks the cedb at db:7070"
```

- **"Port is taken."** Each `ce on` said this once, then served: the
  httpd it stopped was still letting go of the port.
- **web finds db by its name** on the hypervisor's switch, through
  uresolve. It needs no `/etc/hosts` line and no fixed address, and the
  name holds across restarts.
- **To check the name from web:** `vm send web 'ping -c 1 db'`.

**5. The page on the LAN.**

```
vm forward tcp 8081 web:80          # "vm: tcp 8081 forwarded to web port 80"
vm forward                          # the router's address, flows and forwards
```

- **Where it is.** The page is at `http://PC_ADDR:8081/ce/`, and the API
  at `/api/` beside it.
- **Ports to leave alone.** 8080 is hvweb's. On a NAT control hvweb makes
  its own forward; on a bridged control it listens on HV_ADDR itself. The
  router keeps 40000-59999 for itself.
- **A forward is not kept across a restart of VM 0.** `vm forward` needs
  web made, and vmd makes it from the console's shell (GRUB's `-e vmd`),
  while `/etc/rc` runs at the same time. So VM 0's `/etc/rc` tries again
  until web is there. VM 0 has no `sleep` in its PATH, but
  `busybox-mmu` has one:

  ```
  i=0; while [ $i -lt 30 ]; do vm forward tcp 8081 web:80 && break; busybox-mmu sleep 2; i=$((i+1)); done
  ```

  This line was added on 2026-12-26 and has not yet been tried across a
  reboot of VM 0. A forward to web holds when web is stopped and started
  again.

**6. Checking it**, from this host:

```
node tools/ce/ce-remote-check.mjs PC_ADDR:8081 STORE.tar     # or STORE, the folder
```

- **What it asks.**
  - `/api/ping`: a 200 with the store's newest build.
  - `/api/builds`: the store's builds, each one's commit and time.
  - The page: `/ce/` and each of its files, the bytes of
    `src/c4ix/ce/www`.
  - Every build's quick list (test-c4pc-ce's requests as endpoints), each
    answer the oracle's: status, JSON type and value.
- **The result.** It prints ok/FAIL lines, the slowest request, and exits
  0 or 1.
- **The first run:** 459 requests in 42 s, every answer the oracle's; the
  slowest a 500-instruction page of the largest function, 1.6 s.
- **Options.** `--every K` asks a sample, `--build N` one build only, and
  `--no-www` skips the page (a deployment from another tree).

At VM 0, `vm send db ce` and `vm send web ce` show each machine's roles,
what runs, and db's builds.

**What a failure looks like:**
- **`vm stop db`:** `/api/` answers 504, "the upstream did not answer in
  time", after httpd's 5 s. The machine is gone, so nothing refuses web's
  connection. A 502, refused at once, is a cedb that stopped in a running
  machine. `/ce/` still answers 200.
- **`vm up db`:** answers again within 3 s, since db boots from its disk
  and `ce start` runs from `/etc/rc`.
- **Both guests stopped and started:** ping, builds and a sample of the
  quick list are as before. The store is on db's disk.

**What test-c4pc-ce does that an install should not:**

| the test | why | an install |
|---|---|---|
| a store of a dozen programs (`CE_IMAGES`) | crosses the switch in seconds | the whole build (step 1) |
| `nc` + `tar x` from VM 0, unchecked | its guests have no SSH | sftp into db, the CRC compared |
| `swap=0` in c4si's answers | saves writing the swap file | the installer's default |
| vm.cfg rewritten by hand (`args --no-top`, `autostart no`) | checks that the boot-device changes keep a machine's own argument | `vm create ... autostart`; never edit vm.cfg while the machine runs |
| hvprobe, `vm boot web archive/disk` | tests of the hypervisor's guest calls | nothing |
| C4KE and C4DOS machines, `bits=32` refused | tests of `vm create`'s word | nothing |
| `/vm/images` from a staged hd1 | the test PC has no CD of the build | `vm create` copies from VM 0's CD, or they are there |
| `vm forward tcp 8080 web:80` | the test PC has no hvweb | 8081; 8080 is hvweb's |
| 256 MB each | measured with the dozen programs | db 256, web 384 |
| `autostart no` | the test starts each guest itself | `autostart yes` |

## Comparing compilers

plan-cegcc (`~/gate/plans/plan-cegcc.md`, helios): the same sources
compiled by several compilers, each into a build of one **set**, so that
the page can put two side by side. A build's `compiler` and `cflags` say
what made it.

```
tools/ce/ce-corpus.sh --out DIR --db DB --id FIRST [--set NAME] [--progs "tests"] CONFIG...
make ce-corpus [CE_CONFIGS="lc gO0 gO2 gOs"] [CE_DB=.c4pc/ce-corpus/db] [CE_ID=1]
```

| CONFIG | compiler | flags |
|---|---|---|
| `lc` | c4lc (c4sc-host32; c4sp, c4sc and c4fc make the same code) | `-O -mfuse -g`, the ports' default |
| `lcO` | c4lc | `-O -g` |
| `lc0` | c4lc | `-g` |
| `gO0`, `gO2`, `gOs` | gcc's C4 target (`C4_GCC`, c4-gcc) | `-O0 -g`, `-O2 -g`, `-Os -g` |

- Each configuration's images go to `DIR/CONFIG/PROG/NAME.c4r`, and are
  imported as build FIRST, FIRST+1, ... with `--compiler` (`c4lc c4pc
  REV`, `gcc 16.2.0 c4-gcc REV`), `--cflags`, `--set` (default `cmp-REV`)
  and a label. An image that one compiler could not make is left out of
  that build only, with a `skipped` line; ce-check runs at the end.
- **gcc's configurations** need gcc to write source maps (plan-cegcc C0,
  c4-gcc c4-maps, from 2026-12-30): its driver turns `-g` into the target's
  line maps, and c4as writes c4lc's SMAP chunk, so an image is imported as
  c4lc's are. Without maps (an older c4-gcc) ce-corpus refuses them. gcc
  compiles with C4IX's libc headers (`-isystem src/c4ix/libc/include`, as the
  gcc-built ports do) and `-fpermissive`, for c4lc's tests' calls of c4's
  builtins with no declaration. c4lc_l2.c, which calls an int as a function
  (c4lc lets it), is left out of gcc's builds with a `skipped` line.
- **The programs:** `tests`, c4lc's differential battery (the Makefile's
  `C4LC_DIFF`), each file a program. The bench programs (Doom, Duke3D,
  Quake, c4sc, zlib, SQLite) and CoreMark join with gcc's maps.
- **Two builds compared:** cedb's `MATCH` and `CMP` ("The requests") match
  images by path and functions by key, and `OPS` counts a function's
  opcodes.
- **Kept current** by hand: a new set after a change to gcc's toolchain
  or to c4lc. Two sets are kept on the lasting hypervisor; older ones go
  with `--drop` and `--gc`.

## PostgreSQL (plan-cepg)

plan-cepg (`~/gate/plans/plan-cepg.md`, helios): the store in PostgreSQL as a
second backend, chosen by a setting (`cedb -b pg`), CES1 staying the default,
and the two compared on the lasting hypervisor. Built so far:

**pgwire** (`src/c4ix/ce/pgwire.c`, `pgwire.h`, P1), cedb's PostgreSQL
client, needing no libpq and the same at either word size:

```
struct pgw c;  pgw_init(&c);
pgw_open(&c, HOST, PORT, USER, DB, PASSWORD)      0, or -1 and c.err
pgw_query(&c, SQL)                                0, or -1; c.nf fields, c.nr rows
pgw_val(&c, ROW, FIELD), pgw_len(...)             a value (NUL-ended) and its length; 0 for NULL
pgw_copyin(&c, "COPY t FROM STDIN"), pgw_copydata(&c, B, N), pgw_copyend(&c)
pgw_quote(OUT, MAX, S)   E'...'      pgw_unhex(HEX, N, OUT)   a bytea's text      pgw_close, pgw_free
```

- Protocol 3.0 over TCP. Authentication: trust, cleartext and MD5. SCRAM-SHA-256 is
  refused with a message saying to use trust or md5 in pg_hba.conf.
- The simple query protocol, values as text. Several statements in one query leave the
  last one's result.
- COPY FROM STDIN for loading. A COPY asked by `pgw_query` is answered with CopyFail.
- **Errors.** A statement the server refuses leaves the connection open, with `c.err` the
  server's severity, SQLSTATE and message. A connection that ends, or an answer that is
  not well made (a value's length past its message, fewer fields than said), closes it:
  `c.fd` is -1, and the caller opens it again.
- Every u32 on the wire is masked to 32 bits, and MD5 keeps its constants as 16-bit halves,
  so the same source works in 32- and 64-bit C4IX.

**The schema and loading** (`src/c4ix/ce/cepg.c`, P2):

```
cedb load N [-D DIR] [-P HOST:PORT] [-U USER] [-B DATABASE]    build N of the CES1 store into PostgreSQL
     [--part BYTES] [--copy binary|text] [--index-first yes|no]
cedb drop N [-P HOST:PORT] [-U USER] [-B DATABASE]             build N taken out
```

The defaults are 127.0.0.1:5432, user `cedb` and database `ce`. The database should be
`SQL_ASCII` (and C collation), so that a name's bytes past 127 are kept as they are.
- **The tables**, made if not there: `ce_builds` (id, build.txt as `info`, when it was
  loaded), `ce_images`, `ce_files`, `ce_imgfiles`, `ce_funcs`, `ce_syms`, `ce_rows`,
  `ce_refs`, `ce_locals` and `ce_names`. Each row carries its build. Ids are CES1's
  positions, and rows, refs and names keep theirs as `pos`. Every number is CES1's u32 as
  the backend gives it, sign-extended from 32 bits (NONE is -1), in an int4. Names are text
  `COLLATE "C"`, so they sort as CES1's bytes do. `ce_funcs` adds `base`, the name up to
  its first dot.
- **Kept once across builds:** `ce_blobparts` holds each image and each image's patch table
  (its run of patch.rec as little-endian u32s: addr, type, val), by kind, CRC-32 and size,
  in parts of 1 MB (`cedb load --part BYTES`), a row each (id, part, psize, ...), in bytea
  with `STORAGE EXTERNAL`. The 32-bit PostgreSQL cannot take a 26 MB image (the 64-bit
  disk has one) in one COPY line, nor send it back: it ran out of memory on Cyron's db.
  A request reads only the parts it needs.
  `ce_texts` holds each stored source text with its line starts (an int4 array), by CRC
  and size.
- **A load** reads the build through the CES1 backend and sends it with COPY, in one
  transaction, the tables made in it when one is missing. The `ce_builds` row comes last,
  then ANALYZE. A build already loaded is refused, as builds are never rewritten.
  - **COPY's binary format** by default (`--copy text` the other): PostgreSQL parses no
    numbers and no hex.
  - **The new blobs and texts** get their ids in one query (`nextval` over
    `generate_series`), and go in one COPY each, not one a blob.
  - **On a first load**, with no indexes yet, the indexes are made after the data, a sort
    each (`--index-first yes`: before it, as every later load does).
  - Measured in test-ce-pg64's machine, the biggest build alone into a fresh database: 651 s
    as before, 472 s with the indexes after, 413 s binary too. WAL (`wal_level minimal`) and
    shared_buffers made no difference. The rest is PostgreSQL's own work a row, which only
    fewer rows would cut: every later load still keeps the indexes up row by row (a table
    a build would let it make them after too).
- **A drop** deletes the build's rows, then the blobs and texts no build uses now.

Measured in test-ce-pg (32-bit C4IX under c4pc-host at its default speed), loads took
175 s for 16 images of c4lc's tests (388 rows, 327 patches) and 477 s for four 64-bit
programs (5,205 rows, 6,043 refs, 10,610 patches).

**Answering from PostgreSQL** (`cedb -b pg`, P3):

```
cedb -f -b pg [-P HOST:PORT] [-U USER] [-B DATABASE] [-c KB]     serve the builds cedb load put there
cedb on -b pg ...                                                 ... now and at every boot
```

Every request answers with the same bytes as from CES1, so ceapi, the page and the
oracle are the same for both. One connection is kept, and made again when it is lost: a
request asked while PostgreSQL is not there answers 500 with its reason.
- **In SQL** (cedb.c, `pg_` requests): those that search a whole build, IMAGES, FILES,
  FUNCS, SOURCE, LINE, AT, REFS, XREF and SEARCH, in a query or two each. CES1's index
  orders are ORDER BY's. A u32 field that may be NONE is ordered as a u32. A filter
  (`q=`) is a LIKE pattern, escaped. A page's total is `count(*) OVER ()`, or a count of
  its own when the page is past the end.
- **Over the backend interface** (`ce_pgx`, cepg.c): the requests that decode code (FUNC,
  STATS, OPS, CMP, MATCH) run CES1's own code, over records fetched by one query first.
  The decoded function's references and the listed span's rows come as a window. A
  position before it reads as a record that sorts before what is asked for, one after it
  as one that sorts after, so cedb's and c4rx's binary searches find the window and stop
  at its end (`c4rx_prep`, the one hook c4rx has for this). Records are kept by build,
  table and id between requests, up to 60,000 of them.
- **Images and patch tables** are fetched 64 KB at a time, a slice of the part holding the
  offset (`part = OFF / psize`, then `substring`), and kept, by blob across builds, in an LRU
  cache of `-c` KB. Whole 1 MB parts were 2 MB of hex for a few hundred bytes of code: on
  Cyron's db, slices took the warm request list from 368 s to 240 s.
- **`ce_strs`** holds the CES1 strings that are still handles: a reference's target to an
  external name (from code or data) or a stub's, kinds 5, 10 and 11. `cedb load` writes it.
- **A build dropped and loaded again** with the same id is found by its `loaded` time:
  what cedb keeps for it, CMP's sides too, is worked out again.

**On a host** (`tools/ce/cedb-host.sh`, `tools/ce/ce-host.h`: POSIX under C4IX's names),
cedb builds natively, as is, three ways (64-bit, `CE_M32=1` 32-bit, `CE_ILP64=1` int a
word as in 64-bit C4IX). It serves on 127.0.0.1 only. Against a PostgreSQL of the host's,
ce-dbtest.mjs asks it the whole list in seconds, every answer the oracle's. It is for
working on cedb; the tests run it in C4IX.

**ce's way to it** (P4):
- **`ce pg init`** (root) makes this machine's PostgreSQL, the postgres package's
  `/usr/pgsql`, ready for the code engine:
  - a user `postgres` if there is none (uid 70, no password, shell `/bin/false`,
    BusyBox's adduser);
  - its data in `/var/ce/pg` (700, postgres's) and its log in `/var/log/postgres`;
  - initdb (shared_buffers 16 MB, 12 connections), listening on 127.0.0.1 only at ce.conf's
    `pg` port, with no Unix sockets;
  - the role `cedb` and the database `ce` (SQL_ASCII, C).

  It is left as it was found, running or stopped. On a cluster already there it only adds
  what is missing. PostgreSQL's commands run as postgres in ash with a 4 MB stack (it will
  not run as root), so it needs BusyBox's su and ash.
- **`ce pg start | stop`**, and `ce pg load [N...]`: the store's builds (all, or N...) by
  `cedb load`. A build there is refused.
- **`ce on --backend pg`** (ce.conf's `backend`, and `pg` for its address): ce start passes
  `-b pg -P HOST:PORT` to cedb. With PostgreSQL on this machine, ce start starts it first and
  ce stop stops it too. With `ces1`, nothing starts PostgreSQL.

**ce-bench** (`tools/ce/ce-bench.mjs`), for plan-cepg's comparison:

```
node tools/ce/ce-bench.mjs DB --ces1 HOST:PORT[,...] --pg HOST:PORT[,...] [--quick] [--rounds R]
     [--clients N,...] [--only ces1|pg] [--label L] [--json FILE] [--md FILE]
node tools/ce/ce-bench.mjs --compare A.json B.json [--md FILE]
```

- **The latency rounds.** ce-requests.mjs's list (and cmpRequests') is asked R times of one
  cedb of each backend, in turn request by request, with which goes first changing, so
  that both see the same machine. Round 1 is the cold one, the rest warm. Per request
  kind: the median, p95 and slowest, and pg/ces1.
- **Clients at once.** N clients on each backend in turn, each asking the whole list from
  its own place in it, spread over the cedbs given: throughput, median and p95. One cedb
  answers a request at a time over one PostgreSQL connection, so several cedbs (`-p` and
  `/tmp/cedb-PORT.pid` of their own) are what lets PostgreSQL use more than one backend
  and processor.
- **Checked.** Every answer is compared with the oracle's on DB, a copy of the store the
  cedbs serve. The exit is 1 if any is not.
- **The phases' wall-clock times** (UTC) are kept, to lay samples taken in the machine beside
  them. `--compare` puts two runs (one processor against two) side by side.

First numbers, from test-ce-pg (cedb and PostgreSQL in the same 32-bit machine under
c4pc-host, the machine's seconds): the quick list of 725 requests took 345 s from
PostgreSQL and 58 s from CES1. The comparison proper is ce-bench's, on Cyron (plan-cepg P5).
## The backend interface

cedb's requests are written once, over a store's tables (`struct ce_be`,
`src/c4ix/ce/ce_backend.h`). A backend gives:

```
open(db)                    builds(ids, max)             info(build, buf, max)   (build.txt)
use(build)                  count(table)                 rec(table, i, fields)
str(s, buf, max)            text(off, buf, n)            line(i)
image(image, off, buf, n)   close()
```

- Each table is in the order above, with its records' ids as positions.
- Every field is a u32.
- The filters, sorts, binary searches and decoding are cedb's, so another
  database's backend is one more file beside `ce_ces1.c`.
- test-ce-db runs against any backend (`cedb -b NAME`).

**CES1's backend** (`ce_ces1.c`) reads nothing whole. A record is read
where it lies, with `lseek` and `read`, through a block cache (`-c`, 4 MB
by default). It needs neither `mmap` nor `pread` (C4IX's mmap of a file is made
whole at the call: docs/c4ix-mmu.md), and a disk's file is read a span at
a time (vfs.c `vfs_pread`), so a seek is cheap. Each file's
header is checked when a build is first used. The CRCs are not: run
`ce-check` before a store is copied anywhere.

The importers keep the same split. They make tables first
(`tools/ce/ce-tables.mjs`; in C4IX `ceimport.c`), and then a writer
stores them (`ce-write-ces1.mjs`; `ces1_write.c`).

## Tests

| test | tier | what |
|---|---|---|
| test-ce-import | full | 64-bit disk's programs imported twice, byte-identical; ce-check's rules and every image against c4r.js; games, private games and rewrites refused; then `--games` (a 32-bit game and a private game's name): the game in, build.txt's `games: yes` and `--label`'s line, the private one skipped; ce-check passes it, and fails the same build without the games line; `--games` with `--skip-games` refused. plan-cegcc C1: `tools/ce/ce-corpus.sh` compiles c4lc's tests `lc` and `lcO` into builds 1 and 2 of a set (build.txt's `compiler`, `cflags`, `set`, `label`; ce-check passes; the two configurations' code differs); `--skip` and `--skipped`; a bad `--skip`, `--set`, `--skipped` and `--compiler` refused, nothing written; `--drop` then `--gc`, the other build byte for byte as it was; gcc's configurations refused while gcc writes no maps |
| test-ce-importc | full | (plan-cegcc: build 1 with `--compiler`, `--cflags`, `--set`, two `--skipped` and a `--skip`, on both sides; in the machine a second build imported, `--drop` and `--gc`, and a `--drop` of a build not there refused.) ceimport in 64-bit C4IX (c4pc-host64w, 256 MB): the 64-bit disk's programs and the sources the host's import read, on an ext2 hd0, imported by ceimport, and by the host importer here with the same `--rev`, `--made` and `--img-g`; the machine's snapshot, read back with debugfs, the host's file for file (`build.txt` but its source and tool lines), and its `MANIFEST`. In the machine: a build again refused, a game refused, a private game never stored, `--gc` removing a stray build directory, no `LOCK` left (`tools/ce/ce-importc-test.py`). Then `--games --label` with a game and a private game's name, here and in the machine: the private one skipped, the two snapshots file for file again; `--games` with `--skip-games` refused |
| test-ce-db | full | `ce_ops.h` against the machine's opcodes. The store on an ext2 disk in 64-bit C4IX (c4pc-host64w), with cedb serving it. Every answer is compared with `tools/ce/ce-oracle.mjs`'s, which works it out from the store in JavaScript with c4r.js: every image's files and functions in every order; 2,000 functions decoded (`CE_ALL=1`: all) and the largest, and pages of listings; source, lines, offsets, references, names and counts; the requests that must fail; and (plan-cegcc) builds 1 and 2 of a set (c4lc's tests, `lc` and `lcO`, beside the disk as build 3): `CMP`, `MATCH` and `OPS` each way and against a build of no set, and their refusals. Then booted again: `cedb on`, the quick comparison, `cedb off`. In the first boot, `/bin/c4sp` also runs test-ce-lisp's probe against cedb, to the same `probe-ce.txt`. Then ceapi: about 450 requests (`tools/ce/ce-requests.mjs`'s quick list, as endpoints) by this host's c4sp through the forwarded port, every answer the oracle's; by `/bin/c4sp` in the machine, the same bytes (crc32); and timed there in the machine's cycles (`cycles`) |
| test-c4ix-apidispatch | full | httpd in 64-bit C4IX with two upstreams, `tools/ce/ce1-echo.lisp` (a CE1 echo in c4sp) as a pipe child and on a TCP port, asked from this host (`tools/ce/apidispatch-test.py`): static files still served; pipe and TCP; one connection kept across both and a file; an upstream's type and a 200 KB answer; HEAD 405; 502 when the pipe's child ends, and a new child; 503 past `-Q 1`; 504 after 5 s, and a new child; 502 when the TCP upstream ends, and at once after; two fewer connections for two upstreams |
| test-codeengine | full | M1's gate: the 64-bit disk's store on hd0, the machine booted from the root archive in 64-bit C4IX (c4pc-host64w), asked from this host (`tools/ce/codeengine-test.py`). `ce on --disk hd0` and `/etc/rc`'s line; the page's files through `/var/www/ce`; every request of `tools/ce/ce-requests.mjs`'s quick list as an endpoint through httpd, each answer the oracle's (`ce-apitest.mjs http`); the machine's memory after 500 and after 3,000 requests, under 1 MB more; `hload` 8 at once from 4 threads on a list and a function, and a sample again. `/etc/rc` made longer than 4 KB first, and every other line of it still there after `ce on` and `ce off`. Build 2 (the 32-bit disk's programs, none a private game's, and the sources the host's import of them read, staged on hd0) imported in the machine with `ce import`, build 1's files the same CRCs before and after; the oracle has build 2 as the host imported it. The quick list asked of build 2 and a third of it of build 1 (`--build 1`). The machine has 256 MB. Booted again: `ce start` from `/etc/rc`, a sample of each build; `ce off` and nothing on port 80 |
| test-c4pc-ce | full | The code engine on c4pc's hypervisor, in QEMU with KVM: c4pcw64.elf `--hv` (VM 0 the 64-bit C4IX, driven over COM1), its hd1 the 64-bit kernel and disk and a store of a dozen programs (the oracle's). `vm create` on it: 64-bit unless `bits=` says, `bits=32` refused; C4KE and C4DOS of 64-bit words made and up, hello run at C4KE's shell and mandel at C4DOS's prompt. Two guests, db and web, made with `vm create ... bits=64` (each boots saying "64-bit words"), `c4si -a` in each (base and ce, ce on at boot) and booted from their disks; the store sent to db with nc; db `ce on --roles db`, web `--roles api,web --cedb db:7070`; `vm forward tcp 8080 web:80`, and from this host the page and every request of the quick list of each build (build 2 a game of the 32-bit disk's, imported with `--games`), each answer the oracle's. Both stopped and started again: ce from `/etc/rc`, the answers again (`tools/ce/c4pc-ce-test.py`) |
| test-ce-hostnet | full | Two 64-bit machines (c4pc-host64w) on UDP cables to a learning switch in the test, whose third port is a QEMU with no machine (`-M none`) for its user network (QEMU's hub alone gives slirp every frame, and slirp reset web's connections to db): db (`ce on --disk hd0 --roles db`, cedb alone) and web (`ce on --roles api,web --cedb vm2:7070`). From this host through web: the page, and a third of the quick list, each answer the oracle's. db's cedb stopped: `/api/` answers 502 and the page 200. Started again: answers again, a sample compared. `ce off` on both (`tools/ce/ce-hostnet-test.py`) |
| test-ce-remote | full | `tools/ce/ce-remote-check.mjs` ("Deploying", step 6) against `tools/ce/ce-serve.mjs` on this host: the page and ceapi (the native c4sp) over a store of the 64-bit disk's programs. Given the store as a folder, every check and request ok; as a tar, unpacked under `--work` and removed after. What it must catch: another store's build (its `rev`), `/api/builds` FAILED even with `--every 25`; a page file not the tree's, that file FAILED; nothing at the address, FAILED at once; no store named, or a folder that is no store, exit 2 |
| test-ce-lisp | quick | `tools/ce/probe-ce.lisp` with the native c4sp, talking CE1 to `tools/ce/fake-cedb.mjs`, prints `probe-ce.txt` exactly: every escape, `io:`, `net:` and `json:`. Its written form (`c4sp -p`) is a fixed point and runs the same. ceapi's routes: each request of `tools/ce/api-cases.txt` to `fake-cedb.mjs --echo`, the request it made of cedb or the status it answered itself, and 502 with no cedb (`tools/ce/ce-apitest.mjs`). The page: its HTML from answers shaped as cedb's, every kind of operand, a listing in pages, source and references; comparing (plan-cegcc C3): builds' labels and the order offered, base names, library code, CMP's rows (clones summed, only in A or B), their filters, orders and totals, the table, opcodes, the diff, B's rows on A's files, B's links, two counts a source line, `&c=`; the image picker's tree of a build's folders, and the picker driven on stand-in elements (folders opened and shut, a filter typed, Up, Down, Enter and Escape); and ce.js against ce-lib.js and index.html (`tools/ce/ce-page.mjs`) |
| test-gcc-maps | full | gcc's C4 target's source maps (plan-cegcc C0): `tools/ce/gccmap-probe.c` at -O0, -O2 and -Os, with `-g` and `-g0`, as objects and linked images, read by libjs/c4r.js (`tools/ce/gccmap-check.mjs`): `-g` changes no code, data, patch or symbol, only the trailer; the probe in the map's files with its size and CRC-32; its functions (gcc's clones by their names, `kept.constprop.0`); every row's line in the file and rows in order; every line marked `r` with a row at -O0; an inlined static's code with rows, at its own line or the call's; the map through the link. Then the -O2 image imported and ce-check'd. Needs C4_GCC |
| test-ce-pg | full | `cedb load` and `drop` against a real PostgreSQL 17 (the postgres port's tree) in 32-bit C4IX under c4pc-host, started as test-postgres starts it (`tools/ce/ce-pg-run.sh`), with a 32-bit cedb. Builds 1 and 2 (c4lc's tests two ways, a set) and 3 (four 64-bit programs) loaded and timed. Every table of every build checked row for row against the CES1 store, a count and an MD5 each, the images', patch tables' and sources' bytes too (`tools/ce/ce-pgcheck.mjs`). A second load refused. Build 2 dropped: its rows gone, the blobs and texts only it used gone, the 16 sources it shares with build 1 kept. A drop of a build not there refused. Build 2 loaded again, every check as before. Then ce-dbtest.mjs's quick list (725 requests of these builds; `CE_ALL=1` the whole list) answered in the machine by `cedb -1 -b pg -` from PostgreSQL and `cedb -1 -` from the store, each timed, and every answer of both compared with the oracle's on the host (`ce-dbtest.mjs --answers`) |
| test-ce-pg64 | full | test-ce-pg in 64-bit C4IX (c4pc-host64w, c4ix.c4r, the 64-bit disk): the 32-bit PostgreSQL through compat32, with the images' 32-bit libraries at /lib32, and a 64-bit cedb, the shape of the lasting hypervisor's db. Then ce's way (`tools/ce/ce-pg-ce.sh`, this build's ce): `ce pg init` making a cluster of its own (700, postgres's) and leaving it stopped, `ce pg load 1` and a second refused, `ce pg init` again on it running, `ce on --roles db --backend pg` with cedb on 7070 answering from PostgreSQL (asked with nc), `ce stop` taking PostgreSQL down too, `ce off` |
| test-pgwire | quick | pgwire.c built on this host with `tools/ce/pgw-host.h` (POSIX under C4IX's names) three ways (32-bit, 64-bit, and int a word as in 64-bit C4IX), each driver (`tools/ce/pgw-test.c`) against `tools/ce/fake-pg.mjs`, 37 steps: trust, MD5 (right and wrong password), cleartext, SCRAM refused, a refused port, no such host; rows with NULLs and bytea, 20,000 rows, a 300,000-byte value, two results in one query, a notice, an empty query, an error and the next query, COPY of 70 KB read back, COPY refused both ways, the server cutting the connection, answers a few bytes at a time, and two answers not well made; quoting, bytea and MD5's test vectors (`tools/ce/pgwire-test.mjs`). Then pgwire.c compiled by c4lc for 64- and 32-bit C4IX |
| test-ce-stub | quick | The calls c4rlink leaves out (docs/c4-explorer.md 2.7): `tools/ce/stub-probe.c` and `stub-probe-b.c` (two empty functions, one returning 1) compiled `-g -c` and linked as c4rlink links by default, `--no-gc`, `--no-stubs` and `-g0`; the default image runs. Its STUB chunk names the three calls by address, each on main's ADJ 0 or IMM 1 in c4r.js's analyse, before SMAP; the callees and an uncalled function gone; `--no-gc` four calls, `--no-stubs` none and the JSRs, `-g0` no chunk and the same code. Imported by the host importer (ce-check passes); the oracle's FUNC gives kind 11 with the names, REFS and XREF kind=11 the calls; the page says "call to empty I_StartFrame removed by c4rlink" there (`tools/ce/ce-stub-check.mjs`) |
