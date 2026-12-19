# The code engine

The Code Explorer's data in a database of our own, behind a small JSON
API, served by C4IX machines on the C4 hypervisor. The plan is
`~/gate/plans/plan-codeengine.md` (helios), and the findings it rests on
are in `codeengine-investigation.md` beside it.

**Where it stands** (2026-12-19): M1.1 is built. That is this format,
the host importer (`tools/ce/ce-import.mjs`) and the checker
(`tools/ce/ce-check.mjs`), with `make test-ce-import`. Nothing runs in
C4IX yet.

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
- **ceapi.** The JSON API, in Lisp, run by c4sp.
- **httpd.** It serves the page and passes `/api/` on, over pipes or TCP.

M1.2 onwards build cedb, ceapi and the dispatch.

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

**What it skips, always with a line:**
- an image with no source map;
- an image that cannot be read.

**What it refuses.** These are refused unless `--skip-games` is given,
and then each is skipped with a line:
- an image whose map names a path under `games/`;
- a private game's image (registered Blood and ROTT, by name).

No private game's data is ever stored.

**Build ids** are given (`--id`) and never reused. A build already in
`MANIFEST` is refused.

**What `build.txt` records.** The tree's git commit and its time,
`.img_g` and the word sizes. Nothing reads a clock, so the same images
and tree always give the same bytes.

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

A branch inside a function is not a reference.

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

## The backend interface (cedb, M1.2)

cedb calls only these. A backend returns plain records with the ids
above, and the layer above them writes JSON. So another database is
another backend file, and test-ce-db runs against any of them (`cedb -b
NAME`):

```
builds()                                   images(build, q, start, count)
files(build, image)                        funcs(build, image, q, sort, start, count)
func(build, id)                            rows(build, image, from, to)
line(build, file, line, image)             at(build, image, off)
refs(build, func)                          xref(build, kind, target)
search(build, q, kind, start, count)       stats(build, image | func)
image_bytes(build, image)                  close()
```

The importers keep the same split. They make tables first
(`tools/ce/ce-tables.mjs`; in C4IX `ceimport.c`), and then a writer
stores them (`ce-write-ces1.mjs`; `ces1_write.c`).

## Tests

| test | tier | what |
|---|---|---|
| test-ce-import | full | 64-bit disk's programs imported twice, byte-identical; ce-check's rules and every image against c4r.js; games, private games and rewrites refused |
