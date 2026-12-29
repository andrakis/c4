# c4cxx

A translator from a C++ subset to C, whose output c4lc compiles. It exists
for Blood (andrakis/c4-Blood), whose game code is Watcom C++ 10.6 written as
"C with classes". The plan, its subset and milestones are in
[docs/c4cxx-plan.md](../../docs/c4cxx-plan.md).

It is plain C, so gcc builds it on the host (`make c4cxx`) and c4lc can build
it later.

    c4cxx [-E | -parse | -check-types] [-x c|c++] [-I dir] [-isystem dir] [-D name[=value]] [-U name] [-o out] file

- `-E` writes the preprocessed tokens.
- Without `-E` it parses the unit, types it, and writes it out as C (C++
  lowered to C).
- `-parse` stops after parsing.
- `-isystem dir` is `-I` for headers of C: in C++, their functions keep
  their names in C.
- `-check-types` adds `_Static_assert`s of what c4cxx worked out: every
  expression's type (and constant's value), every struct's layout, every
  global's size. gcc `-m32` then confirms them.
- A `.cpp`, `.cc` or `.cxx` file is C++ (`__cplusplus`); `-x` says which.

## State: M1 (2026-11-26)

M1 is the C half of the front end: the preprocessor, the lexer, a C parser
(as c4lc takes it) and a C emitter. The C++ comes in M3 to M5.

The test is c4lc itself. For each unit of a corpus, c4lc compiles it as it
is, and compiles c4cxx's output; the two objects must be the same bytes. It
passes for both `-E` and the parse-and-emit path:

| corpus | units | the same |
|---|---|---|
| c4's `src/tests` (those c4lc compiles alone) | 90 | 90 |
| chocolate-blood's C (engine, MACT, audiolib) | 33 | 32 |
| Duke Nukem 3D (engine, game, audiolib, c4 platform) | 34 | 33 |

Two units are counted apart. In both, c4lc's own `-P` disagrees with gcc's
preprocessor, which agrees with c4cxx (`test-same.sh` checks this every
time):

- **Duke's `menues.c`**: c4lc stringizes the argument of
  `assert(stricmp(kind, "*.MAP") == 0)` as `stricmp ( kind , *.MAP ) == 0`,
  losing the string literal's quotes. C keeps them, escaped.
- **chocolate-blood's `opl3.c`**: `OPL3_Generate4Ch` gets two more locals
  under c4lc's `-P`. Its token dump (`c4lc-ppdump.lisp`) agrees with
  c4cxx's, so the difference is in c4lc's compile path. It is not yet
  found.

`src/tests/c4lc_lex_sample.c` is left out. c4lc turns a backslash-newline
inside a string into a newline character, a c4cc quirk; C removes it, as
c4cxx does.

## State: M2 (2026-11-26)

M2 adds C's types (`types.c`) and a semantic pass (`sema.c`):

- **Declarations:** every declaration resolves to a type.
- **Structs:** structs and unions are laid out as c4lc's 32-bit target
  lays them out, which is gcc `-m32`'s layout, including `#pragma pack`,
  `__attribute__((packed))`, `aligned(N)` and bit-fields.
- **Enums:** enumerators get their values.
- **Expressions:** every expression is typed by C's rules: the integer
  promotions, the usual arithmetic conversions, pointer arithmetic, members
  through anonymous members, constants typed by value and suffix, and string
  literals as `char` arrays.
- **Constants:** integer constants are folded for array sizes, bit-field
  widths, enum values and case labels. Arrays without a length take it from
  their initializer, through brace elision.

The oracle is gcc `-m32`: `test-types.sh` compiles `-check-types`'s output,
and every assertion must hold.

| corpus | units gcc confirms |
|---|---|
| c4's `src/tests` (those c4lc and gcc both compile) | 83 of 83 |
| chocolate-blood's C | 33 of 33 |
| Duke Nukem 3D | 34 of 34 |

That is over 150,000 assertions in four of Duke's units alone. The
byte-identical objects of M1 still hold.

c4lc accepts some things gcc does not. sema gives them a fallback type and
does not assert them:

- a pointer in division, or added to a pointer;
- a call through a word holding a function's address;
- `static const int M = ...; int t[M];`, which is a constant to c4lc as
  it is in C++.

## State: M3 (2026-11-27)

M3 adds classes without inheritance or `virtual`, lowered to C:

- **Classes** become C structs of their data members. A class or enum tag
  is a type name, printed as `struct X`.
- **Member functions** become `X__name (struct X *this, ...)`, declared
  after the struct. Inside them, a member's name is `this->name`. A call
  `obj.f (a)` is `X__f (&obj, a)`, and `p->f (a)` is `X__f (p, a)`. Those
  defined in the class body are `static` in each unit that sees the class.
- **Constructors** are `X__C`, which return `this`. A constructor builds the
  members in declaration order, from its init list or by their own
  constructors, then runs its body. **Destructors** are `X__D`: the body,
  then the members' destructors, last first. A class whose members need
  either gets one made.
- **Objects:** a constructor is called after the declaration (`X x (1)`,
  `X x = 5`). The destructors run at the end of the block, and before a
  `return`, `break` or `continue` that leaves it. A returned value is kept
  in `__c4x_r` first.
- **Globals** with constructors, and globals initialized by what C cannot
  initialize them with (`int Mouse::X = Mouse::rangeX >> 1`), are built in
  the unit's `static void __attribute__ ((constructor)) __c4x_init_<unit>`.
  Their destructors run in `__c4x_fini_<unit>`. These use c4's `.c4r`
  constructor and destructor lists (plan section 3.6).
- **Static members** are globals named `X__name`.
- **References** are pointers. Binding takes the address, and each use
  dereferences. A `const T&` bound to an rvalue gets `(T [1]) { v }`, an
  array of one that decays to the pointer. c4lc takes no scalar compound
  literal.
- **Default arguments** are filled in at each call.
- **`bool`** is `_Bool`, and `true`/`false` are 1 and 0.
- **A `const` at file scope** is `static`, as C++ makes it. Where C wants a
  constant (array sizes, case labels, enumerators, bit-field widths,
  initializers), its uses print as its value.
- **Anonymous unions and structs** in a class get names (`_u0`), and member
  access goes through them. c4lc has none.
- **Nested types and typedefs** go before the class, at file scope, under
  their own names. `X::Inner` reads as `Inner`.
- **`extern "C"`** is read in both forms, block and single declaration.

Names carry no parameter codes yet. M4 adds them (plan section 3.4).

Refused with a message, for M4 and M5:

- overloaded functions and members, member operators, and a class's
  temporaries `X (...)` (M4);
- base classes, `virtual`, `new` and `delete` (M5).

Refused with a message, as the plan's subset says:

- a `goto` where objects with destructors are in scope;
- a reference (not const) to an rvalue, and a const reference to a class
  rvalue;
- static locals with constructors or run-time initializers;
- arrays of objects with constructors or destructors, and objects with
  destructors declared in a `for`;
- local classes with member functions;
- templates, namespaces, `using`, exceptions, and the `*_cast`s.

The tests:

- **Programs:** `test-cxx.sh` runs each `tests/t_class*.cpp` three ways.
  g++ `-m32` builds the reference. c4cxx's C is then built by gcc `-m32`,
  and by c4lc to run on `c4m32`. All three must print the same, and gcc
  must confirm the types of the C (`-check-types`). The programs are a
  `Rect`, a stack, constructors and destructors writing to a log at
  `return`/`break`/`continue`, references swapping, `const Error&`, a
  reference return, anonymous unions, nested types, globals with
  constructors and run-time initializers. 4 of 4 pass, and the 5
  `tests/e_*.cpp` are refused with the message each expects.
- **Blood:** `blood-units.sh -parse`: all 80 of Blood's C++ units parse
  (Blood-RE's game and qtools, as c4-Blood's `host.sh` builds them). Blood's
  headers parse as C++ declarations, M2's deferred test.
- **The C corpora:** M1's byte-identical objects and M2's gcc-confirmed
  types still hold.

All of it is in `make test-c4cxx`.

Blood's units translated in full, 7 of 80 (qtools' getopt, helix, iob,
misc, pqueue, qheap and qmouse), compile with both gcc and c4lc. The rest
stop at what M4 and M5 bring:

- **Inheritance (M5):** nearly all of them, at one header, qtools'
  `resource.h` (`struct DICTNODE : CACHENODE`).
- **Overloading (M4):** overloaded functions (`credits.h`, debug4g, key,
  textio) and members (`inifile.h`, `gfx.h`), and a temporary
  `Error (...)` (error.cpp).

## State: M4 (2026-11-27)

M4 adds overloading:

- **Mangling** (plan section 3.4): every function of C++ linkage is named
  in C by its parameters' codes, so that each unit names it the same:
  `FindSector__iiiPi`, `Rect__C__iiii`, `Rect__op_andeq__R4Rect`,
  `CMenuTextMgr__GetFontInfo__iPcPiPi`. Destructors are `X__D`. `extern
  "C"` functions and `main` keep their names, as do the functions of
  headers found through `-isystem` (c4's libc, which has no `extern "C"`
  of its own), as an old C++ compiler took a system's headers.
- **Overload resolution** (plan section 3.3), for free functions, member
  functions and constructors. Each argument ranks as one of:
  - exact, with exact-but-`const`-added below it (`int&` beats
    `const int&`, `char*` beats `const char*`);
  - a string literal as `char *`;
  - a promotion;
  - a conversion;
  - `...`.

  Default arguments count. The best candidate must be at least as good on
  every argument and better on one; otherwise the call is an error that
  lists the candidates. Enumerators have their enum's type, so `evPost`
  on `COMMAND_ID` and on `CALLBACK_ID` are told apart. A string literal is
  `const char [N]`. An enum promotes to `int`, as C++ promotes it.
- **Constructors**, overloaded, are chosen by their arguments: in
  declarations, init lists, `X x = v` (a user's copy constructor
  included) and temporaries.
- **Member operators**: `a[i]`, `!a`, `a &= b`, `a == b`, `++a`, `a++`
  (`operator++ (int)`) and the rest call `X__op_idx`, `X__op_not`,
  `X__op_andeq`... when the operand's class has the operator. A reference
  result is the object (`gDudeInfo[11].x = 1`).
- **Temporaries** `X (args)` of a class without a destructor are built in
  a hidden local of the function, `*X__C__... (&__c4x_t0, args)`, which is
  an lvalue, so that a `const X&` takes its address (`curHandler (Error
  (module, line, buffer))`).
- **`inline`** functions are `static`, because C99's `inline` alone
  defines nothing outside the unit.

The tests (`test-cxx.sh`):

- **`t_over1.cpp`**: Blood's overloads, `evPost` on two enums,
  `sndStartSample (char *, ...)` and `(ulong, ...)` with default
  arguments, `FindSector` with 3 and 4 arguments, `LevelWarp ()`. With
  them, a set of `kind (...)` overloads, one call per rank, and overloaded
  and static members.
- **`t_over2.cpp`**: qtools' `Rect`, with three constructors (a copy
  constructor among them), `operator!` and `operator&=`. Also an
  `operator[]` returning a reference, qtools' `Error` as a temporary for
  a handler called through a pointer, and `operator++` before and after.
- **Refusals**: `e_ambiguous.cpp` and `e_nofit.cpp` must be refused, with
  the candidates listed.

All 6 programs print as g++ `-m32`'s do, through gcc and through c4lc, and
gcc confirms their types.

Blood: 13 of the 80 units now translate in full (qtools: debug4g, error,
getopt, gfx, helix, inifile, iob, key, misc, pqueue, qheap, qmouse,
textio), and each compiles with gcc and c4lc. The other 67 all stop at one
place, qtools' `resource.h`, whose `DICTNODE` derives from `CACHENODE`.
That is inheritance, M5.

## State: M5 (2026-11-27)

M5 adds inheritance, virtual functions, `new` and `delete`, and the
globals Blood has:

- **Inheritance** (plan section 3.2): one public base, which in C is the
  class's first member, `_b`: `struct TextButton { struct Button _b; ...
  }`. A base's member `p->x` is `p->_b._b.x`. A pointer to a derived class
  converts to its base's by a cast at offset 0, in arguments,
  assignments, initializers, returns and references, and overload
  resolution ranks that as a conversion. A base's members are the derived
  class's, unless its own of the same name hide them. `Base::f ()` calls
  the base's function, never through the vtable.
- **Constructors and destructors** in C++'s order: the base (the init
  list's constructor, or its default one), `_vp`, the members, the body.
  A destructor sets `_vp` back, runs the body, destroys the members last
  first, then the base.
- **Virtual functions:** the polymorphic root's first member is `const
  struct X__vt *_vp`. `struct X__vt` has a function pointer per slot, the
  base's slots first, each typed with `this` of the class that introduced
  it. An override is cast to its slot's type in the vtable. A call of a
  virtual function, unless qualified, goes through the vtable:
  `((const struct Panel__vt *) p->_b._b._vp)->Paint__iic ((struct Widget
  *) p, x, y, c)`. An object expression that is not simple goes into a
  hidden local first. A virtual destructor takes the slot `_dtor`. A pure
  virtual's slot holds `__c4x_pure`. Virtual calls from constructors and
  destructors reach the class's own functions, as in C++.
- **Where the vtable goes** (Itanium's key-function rule): the unit that
  defines the class's first virtual function that is neither pure nor
  inline defines `X__vtbl`, and every other unit declares it `extern`. A
  class without one (Blood's `Widget`, `HeadWidget`, and the savers with
  all their functions in the class) has a `static` copy in each unit.
- **`new` and `delete`** (plan section 3.7), on the runtime
  `rt/libc4cxx.c`, which is C for c4lc and gcc:
  - `new T (args)` is `T__C__codes ((struct T *) __c4x_new (sizeof
    (struct T)), args)`.
  - `new T[n]` of a class with a constructor or destructor builds each
    element in `__c4x_new_vec`. When the class has a destructor, it keeps
    the count before the elements.
  - `delete p` runs the destructor, through the vtable when the
    destructor is virtual (`__c4x_delete_v`, given the slot's index), and
    frees the storage.
  - `delete[]` destroys the elements last first.
- **Globals:**
  - A global array of class objects is built element by element in the
    unit's initializer and destroyed, last first, after `main`.
  - A struct whose initializer list holds values known only at run time
    (Blood's `AISTATE`s) is assigned from a compound literal in the
    initializer.
  - The units' initializers run in link order. c4rlink appends the
    units' constructor lists in command-line order, and C4IX's loader,
    C4DOS's `dosload.c` and c4m's `load-c4r.c` all run the list before
    `main` (read in their source; run here only on c4m).
- **Also:**
  - Default arguments add up over a function's declarations (Blood's
    headers have them, its definitions not).
  - `c ? COMMAND_ID_1 : COMMAND_ID_0` has the enum's type, so `evPost`'s
    overloads are told apart.
  - A static member's definition outside its class is external, const
    or not, and a `static` written on it (Watcom took that, g++ does not)
    is dropped.
  - Constructors and destructors are no longer entered in their class's
    scope, where they hid the class's name inside its member functions.

Refused, as the plan's subset says: multiple inheritance, virtual base
classes, a class with virtual functions whose base has none, local or
unnamed classes with virtual functions, `new T[n] (...)`, `new T (...)` of
a type without a constructor, and arrays of class objects other than
globals of one dimension without an initializer.

The tests (`test-cxx.sh`): a program is a `tests/t_*.cpp`, or a
directory `tests/m_*/` of units linked in their names' order. Each way of
building links the runtime: `tests/rt-gxx.cpp` (`new`, `delete` and the
pure virtual handler, since this host has no 32-bit C++ library) for g++,
and `rt/libc4cxx.c` for c4cxx's C. c4lc compiles each unit with `-c`, and
`c4rlink32` links them.

- **`t_virt1.cpp`**: a Widget tree in the shape of Blood's `gui.h`,
  painted and deleted through base pointers. It has pure virtuals, a
  virtual destructor in the class, a key function outside it, a class
  whose virtuals are all inline, overrides two levels down, `Base::f ()`
  from an override, virtual calls from constructors and destructors, and
  each kind of derived-to-base conversion.
- **`t_virt2.cpp`**: `new` and `delete` of each kind. qtools'
  `DICTNODE : CACHENODE`, `new[]` and `delete[]` of a class with a
  constructor and destructor and of one with a constructor only, `delete`
  of 0, and a class whose base and member both have destructors.
- **`t_virt3.cpp`**: Blood's globals. `AISTATE`s whose lists hold a seq
  client registered by another global's initializer, a global array of
  menu items, default arguments from a declaration, `evPost` on a `?:`,
  and a static const member defined outside its class.
- **`m_loadsave/`**: Blood-RE's `LoadSave` registry across three units,
  packed as Blood was built. The head is built first in its unit, and
  every saver's constructor joins the list in link order. There are key
  function vtables in their units, and static ones.
- **Refusals**: `e_multiple.cpp` and `e_polybase.cpp`.

All 10 programs print as g++ `-m32`'s do, through gcc and through c4lc,
and gcc confirms their types. All 7 refusals are refused.

Blood: 79 of the 80 units translate in full. The other, `tile.cpp`,
calls `tmpnam`, which C4IX's libc does not declare. gcc `-m32` compiles
all 79 (with `-fpermissive`: c4's libc declares `memset` and the like on
`char *`). c4lc compiles 17. The other 62 stop at what c4lc lacks, not at
c4cxx's output:

- **Bit-fields** (57 units, from `PICANM` in `build.h` on): c4lc has none,
  the plan's M2b.
- **Parameters of function type** (5 units): mact's `control.h` declares
  `CONTROL_CenterJoystick (void CenterCenter (void), ...)`.

## State: M6, first part (2026-11-27)

All 80 of Blood's C++ units translate, and both gcc `-m32` and c4lc
compile every one (`blood-units.sh -compile`, now in `make test-c4cxx`).
What it took:

- **In c4lc and c4fc** (their own commits; c4lc-design §14.15 and §14.16):
  - bit-fields, by gcc's layout and by MSVC's under the new
    `-mms-bitfields`, which Blood's host build uses (`PICANM`, `XSPRITE`
    and the rest);
  - a local's initializer list that sets bit-fields (`EVENT evn = { a1,
    a2, 0, 0 }`);
  - pointers to arrays, `byte (*gammaTable)[256]` and its cast;
  - `extern AISTATE handIdle;` under `-c`, of a struct the unit never
    defines.
- **In C4IX's libc** (its own commit): `tmpnam`, which `tile.cpp` calls.
- **In c4cxx:**
  - `-fshort-enums`, `-mms-bitfields` and `-funsigned-char`. These are
    the layouts Blood's host build gives g++, as Watcom had them, so that
    what c4cxx works out itself (an array's length from a `sizeof`)
    agrees with gcc's.
  - A parameter of function type (mact's `control.h`, `void
    CONTROL_CenterJoystick (void CenterCenter (void), ...)`) is written as
    the pointer C makes it, which c4lc takes.
  - A bit-field narrower than `int` promotes to `int` in arithmetic, and
    an assignment to one, or its `++`, keeps its bit-field mark (gcc gives
    such an expression no `typeof`).

Tests (`test-cxx.sh`):

- **`t_bits.cpp`**: an `XSPRITE`-shaped struct and a class setting its
  bit-fields through pointers, compound assignments, `++` and `--`; and
  parameters of function type.
- **`w_watcom.cpp`**: Watcom's layouts. Enum sizes (`GAMEOPTIONS`), an
  `INPUT`-shaped packed struct, a double aligned to 8, array lengths from
  `sizeof`, unsigned plain `char`. A `w_*.cpp` program has
  `-fshort-enums -mms-bitfields -funsigned-char` in g++, c4cxx and gcc,
  and no c4lc run, since c4lc has no `-fshort-enums` or
  `-funsigned-char` yet.

All 12 programs print as g++ `-m32`'s do.

Still M6: the oracle. Blood built from c4cxx's C by gcc `-m32` must play
B0's demos with B0's checksums, frame for frame, and the class sizes must
be checked against g++'s.

## State: M7 (2026-11-27)

**M7 passes: c4's Blood plays the shareware's demo loop as the host
build does.** M7's first test was wrong: under `-nodemo`
Blood plays no demo, so it compared the title screen and the menu, and
c4lc's Blood could not have played one (a multi-character constant was
its last byte). The test now (`blood-c4lc.sh`, `make
test-c4cxx-blood-c4lc`) plays Blood's own demo loop on the bare machine,
under C4DOS and inside C4IX, against B0 (docs/c4cxx-plan.md 4.11).

What it took besides: c4lc's and c4fc's `-conforming` multi-character
constants, gcc's; c4cxx `-fargs-rtl` (emit.c), a call's arguments in g++
-m32's order; C4IX's libc: `%lld` at 32 bits, directories as
`c4dos.dir` listings on the bare machine and under C4DOS, a stable
`qsort`, as glibc's.

Blood reads outside its arrays: `xsector[-1]` for a sector without an
xsector, and `gUpperLink[-1]` in warp.cpp's `CheckLink`. What it finds
there depends on how the linker laid out the globals. So B0 is now built
the way DOS Blood was: `blood-b0.sh` runs host.sh unchanged with
`-fno-toplevel-reorder` (globals in the source's order, as Watcom and
c4rlink lay them out), and links Watcom's `rand` (`b0/rand.c`, which is
C4IX libc's generator) in place of glibc's.

In that order the demo loop stopped after frame 228 at `ERROR (235)
warp.cpp`, because `gUpperLink[-1]` is `velCeil`'s last entry, 0. c4-Blood
fc1ff9b fixes the out-of-range reads that AddressSanitizer found in the
demo loop, plus one inside Blood's own heap (a tile's slack) that a gdb
watchpoint found (docs/c4cxx-plan.md 4.11). Now c4's Blood plays every
one of B0's 4000 frames, the whole demo loop, on the bare machine, under
C4DOS and in C4IX (total ef9f8bb2 on each, with `OS_FRAMES=4000`; the
default runs 1000 frames on the two systems). The oracle still passes
(4000 frames).

## M6, done (2026-11-27)

**The oracle passes.** Blood built from c4cxx's C by gcc `-m32` plays the
shareware 1.11A's demos (BS111A) with the checksums of c4-Blood's host
build (B0, g++), frame for frame: 4000 frames, about 24 minutes of game
time across the demos, every frame's checksum the same, total `4e6389c4`
(800 frames give B0's `744cafc0`). Each struct and class c4cxx writes
has g++'s size, unit by unit. `src/c4cxx/blood-oracle.sh` is the whole
of it, and `make test-c4cxx-blood` runs it. It needs c4-Blood and
`BLOOD_RUN`, a directory of the game's files with `BLOOD.CFG`, and it
takes minutes. The steps:

1. **B0:** c4-Blood's `c4/host.sh`.
2. **Every C++ unit through c4cxx:** all 80 of Blood's and
   `c4/netnone.cpp`. c4cxx reads the host's headers (glibc's and gcc's,
   after c4-Blood's own) as g++ reads them: with Watcom's layouts
   (`-fshort-enums -mms-bitfields -funsigned-char`) and gcc's
   `__GNUC__` and `__i386__`, so that glibc takes the paths it takes for
   g++. Then gcc `-m32` compiles each with host.sh's flags, and with
   `-fno-common`, since C++ has no common symbols.
3. **The link,** as host.sh links: `loadsave` first (Blood-RE builds
   `LoadSave::head` in a global constructor that its savers link onto),
   host.sh's C objects, and `rt/libc4cxx.c` in place of `c4/cxxrt.cpp`.
4. **The demos:** both programs play them, every frame's checksum
   printed (`-sum 1`), and the two lists must be the same.
5. **The sizes:** with gdb, each struct and class c4cxx defined in a
   unit, in g++'s object for that unit and in c4cxx's.

What it took in c4cxx, besides the first part:

- **glibc's and gcc's headers** in C++:
  - `__builtin_va_list` (a type of its own: `Ty`'s new `cname` names it
    for the checks);
  - `__builtin_va_arg (ap, T)` and `__builtin_offsetof (T, m)` (new
    nodes, since both take a type);
  - other `__builtin_` functions called undeclared;
  - `wchar_t` (gcc `-m32`'s `long`);
  - `_Float32` to `_Float64x`;
  - exception specifications (`throw ()`, `noexcept`), which mean nothing
    with no exceptions;
  - asm labels (`__REDIRECT`);
  - `extern "C++"` inside `extern "C"`, as a stack of linkages.
- **A declaration directly in `extern "C"`** is `extern` ([dcl.link]).
  Before, key.h's `extern "C" volatile byte keystatus[256];` was a
  definition in every unit; common symbols had hidden that.
- **A class with no data** is one byte, as in g++ (`_e`, for `CFX` and
  `CCheatMgr`).

One thing B0 relies on: Blood calls `CheckLink` with sector -1 and reads
`gUpperLink[-1]`, which is `gLowerLink`'s last element in both builds
once c4cxx's C has no common symbols. With them, the linker put
`baseSprite` there, and a warp marker seemed to exist.

Test: `g_gnu.cpp` (the builtins, `extern "C++"`, `throw ()`, an asm label,
`wchar_t`, `extern "C"`'s declaration). A `g_*.cpp` runs through g++ and
c4cxx with gcc, not c4lc.

Not done, for M7: c4lc has no `-fshort-enums` or `-funsigned-char` yet, so
Blood through c4lc does not yet have Watcom's layouts. c4lc compiles
every unit (`blood-units.sh -compile`), but nothing links or runs that
yet.

## MySQL 5.1 (from 2026-12-28)

c4cxx's next target is MySQL 5.1.73's server, the last MySQL that builds
with autoconf and C++98: about 430,000 lines of C++ in 135 units (sql/, the
C++ clients and the storage engines' handlers) beside 547,000 of C. It uses
no exceptions, no RTTI and no C++ library, but most of the rest of C++98:
10 class templates (693 instantiated functions; non-type parameters, full
specializations, function and member templates), multiple inheritance in 9
class layouts, a vptr below an empty base (`handler : Sql_alloc`), class
`operator new` in 16 classes with 558 placement-new sites, pointers to data
members and to virtual member functions, `goto` out of scopes with
destructors (2,231), namespaces and the named casts. It brings its own
`operator new`, `delete` and `__cxa_pure_virtual` (mysys/my_new.cc). The
plan grows c4cxx in steps, each with its own tests: C++98 basics, object
lifetime, Itanium layout with multiple inheritance, `new`/`delete`, member
pointers, link-once definitions (c4lc and c4rlink), templates (by replaying
a template's tokens with its arguments bound), MySQL's units, then mysqld
built from c4cxx's C by gcc against R0's test results, then by c4lc, then
running in C4IX.

### X0, the references (2026-12-28)

- **R0** (`mysql-r0.sh build`): MySQL 5.1.73 built natively by gcc and g++
  `-m32 -fno-exceptions -fno-rtti` with its own configure and Makefiles,
  the engines C4IX's configure chose, and no C++ library: mysqld links with
  an empty libstdc++. Its x86 text is 5.2 MB at `-O1`.
- **R0's tests** (`mysql-r0.sh mtr`): the main suite runs 321 tests in
  86 s on 6 workers: 310 pass, 11 fail, 164 are skipped (InnoDB, SSL,
  partitions and the like are not built) and 4 are disabled, the same on
  every run. The 11 are the 2013 suite on 2026's hosts: event schedules in
  2020 now in the past (events_1, events_2, events_bugs), results recorded
  at 64 bits (myisam, variables, mysql_client_test), optimizer plans
  (group_min_max, distinct, type_timestamp), repair and mysqldump. Later
  builds are held to R0's list, not to all passing.
- **The quick subset** (`mysql-r0.sh quick`, `mysql/quick.txt`): 90 of the
  tests that pass, across SQL, functions, types, the three engines, stored
  routines, triggers, views and prepared statements: 7.1 s of test time
  natively, for gates against a server much slower than native.
- **The units** (`mysql-units.sh`, `make test-c4cxx-mysql`): g++ `-m32`
  compiles all 135 with C4IX's config.h (`mysql/config.h`, which MySQL's
  configure wrote inside C4IX) and no C++ library: the oracle every later
  step keeps. c4cxx parses 2 of them, with glibc's or C4IX's headers: every
  other unit stops at `include/my_compiler.h:86`, a template, with C4IX's
  headers, or at `#include_next` in glibc's `limits.h`, which c4cxx does not
  take yet.
- **C4IX's libc headers are not yet C++**: `size_t` is `int` (unless
  `__C4IX_UNSIGNED_SIZE_T`) and `memcpy` and its kin take `char *` and an
  `int`. g++ rejects MySQL with them, so the units' oracle uses glibc's,
  and the first step makes C4IX's right for C++.

### X1, MySQL parses (2026-12-28)

**All 135 of MySQL's C++ units parse** (`mysql-units.sh -parse`, with
C4IX's headers and with glibc's), from 2 before. The plan's order changed
here: every unit stopped at the templates in `include/my_compiler.h`, so
the parser came first, all of it, and the sweep of MySQL's units now shows
what sema needs next, most common first. What the parser takes now:

- **Templates, kept as their tokens** (`Template` in ast.h, `ND_TEMPLATE`):
  `template <class T, size_t N = 4>` declarations of classes and functions,
  explicit specializations (`template<> struct my_alignment_imp<4>`), out-
  of-line members (`template <class T> int THD::f (T *)`), member templates,
  explicit instantiations. A class or function template's name is known to
  the parser, so `X<args>` reads as a template-id in types, functional casts
  and base initializers, and `f<args>`; a `>` inside the arguments closes
  them, and `>>` closes two. Sema does not instantiate them yet: a use is
  refused with a message.
- **Class scopes**: a member's name hides the same name outside the class
  in its member functions, defined in the class or as `X::f` outside, and in
  classes derived from it (`File_parser`'s member `file_type` beside the
  enum `file_type`). Nested types stay at file scope under their own names.
- `static_cast`, `const_cast` and `reinterpret_cast` (lowered as C casts; to
  a reference, `*(T *) &x`); `if (int e = f ())`; the unnamed namespace
  (its functions and objects static); `using Base::name;` in a class; a
  function typedef in a class; `enum X::Y` and `X::Y::Z`; `X::Y::f` defined
  outside; `(X (a, b))` as a functional cast in parentheses.
- **Parsed and refused for now**, each by its own message: pointers to
  members (`ulong SV::*`, `.*`, `->*`), `new (args) T`, explicit destructor
  calls (`p->~X ()`, `obj.X::~X ()`), a base's `X::operator= (rhs)` called by
  name. Named namespaces are refused (MySQL has none).
- **For glibc's headers** (the gcc oracle): `#include_next`, gcc's
  statement expressions and `__extension__` in expressions, asm statements
  (kept as their text), `__alignof__`, and `__builtin_offsetof (T, a.b[i])`.
- **Fixed in passing:** a comma expression in `?:`'s middle operand is now
  written in parentheses, which c4lc wants (`src/tests/c4lc_ternreuse.c`'s
  output did not compile with c4lc).
- **C4IX's libc** gained `sys/ttydefaults.h` (libedit's `readline.h` wants it).

`mysql-units.sh -translate` gets 3 units through. Sema's first gaps come
before any template is used: with C4IX's headers, libc.h's `char *stpcpy
(char *, char *)` against MySQL's own `(char *, const char *)` (two `extern
"C"` functions to C++, so libc.h must be made right for C++), and with
glibc's, `__typeof`. Then templates' instantiation, in every unit.

Tests (`test-cxx.sh`): `t_cxx98a.cpp` (the named casts, `if` declarations,
the unnamed namespace, `using`, a function typedef in a class, nested types
through two classes, a member hiding an enum, `?:` with a comma),
`g_gnu2.cpp` (statement expressions, `__alignof__`, asm, offsetof with an
index), and a new kind, `p_*.cpp`, programs that g++ `-fsyntax-only` and
`c4cxx -parse` must both take: `p_templates.cpp` (MySQL's templates in
their shapes) and `p_members.cpp` (pointers to members, placement new,
class `operator new`, explicit destructor calls). The refusals
`e_template.cpp`, `e_tclass.cpp`, `e_memptr.cpp`, `e_namespace.cpp`.

### X2, first part: what MySQL's headers need (2026-12-28)

What the sweep of MySQL's units (`mysql-units.sh -translate -c4ix`) asked
for next, in its order; each with a program in `tests/` that prints as g++
`-m32`'s does, through gcc and through c4lc on c4m32:

- **Templates instantiated** (plan section 8, `t_tmpl1.cpp`): a use
  `X<args>` copies the template's tokens, its name made the instance's
  (`List_I4Item_E`), a type parameter a typedef of its argument that the C
  declares (`List_I4Item_E__T`), a value parameter its number; the copy is
  parsed and typed at file scope and printed before the declaration that
  needed it, once in a unit. Explicit specializations are chosen by their
  arguments (`Bitmap<64>`), defaults fill missing arguments, members
  defined outside the class (`template <class T> T *List<T>::nth (int)`)
  are made for each instance, a base `X<args>` and its init list entry by
  the template's name work. Function templates deduce from `T`, `T *`,
  `const T &` and `X<T> &`, or take `f<int> (...)`, and are static in each
  unit. Not yet: member templates (`THD::binlog_prepare_pending_rows_event`),
  partial specializations (refused), function specializations (refused).
- **`new` and `delete`** (`t_mi1.cpp`): `new (args) T` and a class's own
  `operator new`, by overload resolution, then the constructor only if the
  storage is not 0 (MySQL's `operator new`s are `throw ()`: 0 for no
  memory); `delete` of a class with its own `operator delete` calls it, and
  through a virtual destructor its deleting destructor (`X__DD`, the vtable
  slot `_ddel`), so that the dynamic class's operator delete gets the
  storage. The runtime gained `__c4x_delete_dd`.
- **Several bases and Itanium's layout, first part** (`t_mi1.cpp`): a
  polymorphic class over a base without virtuals (`handler : Sql_alloc`,
  `st_lex : Query_tables_list`), with its own vtable pointer first; an empty
  base takes no room (as Itanium's); several bases with data, each at its
  offset (`_bN`); conversions to a base at an offset are `&p->_bN` (0 kept
  0), and casts back subtract the offset; every base built and destroyed in
  order, an empty one at `this`. Sizes agree with g++'s in the tests.
- **A second polymorphic base** (`t_mi2.cpp`: THD : Statement : ilink,
  Query_arena; Item_splocal's Settable_routine_parameter): each such
  base's subobject has a vtable of its own for the class (`C__vtbl_N`),
  whose entries overridden above it are thunks adjusting `this`
  (`X__f__codes__thnN`); constructors, destructors and the implicit copy set
  those vtable pointers; a virtual call of such a base's function on the
  derived class goes through its subobject; a function overriding such a
  base's virtual is virtual. Not yet: `delete` through a pointer to such a
  base (it frees at the subobject's address), virtual bases (refused).
- **`const` overloads** (`t_const1.cpp`): `f () const` is a function of its
  own (`X__f__vK`); a const object takes only const ones, `this` in a const
  member function is const, and otherwise the non-const one wins.
- **Pointers to members** (`t_pm1.cpp`): a data member's is its offset
  (`int` in C), a member function's `struct __c4x_pmf { void *f; int adj;
  }`, `f` the function or (X3) its vtable slot with `adj`'s low bit set; `&X::m`, `.*`,
  `->*`, and calls through them, virtual or not (`Item::walk`).
- **The implicit copy constructor** (`t_arr1.cpp`), made once in a unit
  when a copy needs more than the bytes: the bytes, then the copy
  constructors of bases and members that have them, and the vtable pointer.
- **Arrays of objects** as members (`my_decimal dec_buf[3]`) and locals,
  element by element (up to 64), destroyed last first; members of an
  anonymous union in an init list; a base named by a typedef and built as a
  copy (`my_decimal : decimal_t`); `Base::operator=` by name, of a class
  without one, as a struct assignment.
- A C function declared again with other parameters (MySQL's `stpcpy`
  against libc.h's) is the one function, of its first type; `__typeof`;
  `__builtin_offsetof` and `__alignof__` written as their values for c4lc.

`mysql-units.sh -translate -c4ix`: 79 of 135 units translate, from 3. Of the rest, 27 stop at a `goto` out of a scope with destructors, 20 at `table_def`'s constructors, and the others at one thing each (temporaries with destructors, `new (root) T[n]` of a class, the address of an overloaded function, a member template).

### X2, second part: every MySQL unit translates (2026-12-28)

- **`goto` out of scopes with objects to destroy** (`t_life1.cpp`,
  MySQL's `goto err;`): the labels of a function are found first, with the
  scopes around each; a `goto` destroys, last first, the objects of each
  scope it leaves, and a jump back in the same scope those made since the
  label. A label just before a declaration is written `label: ;`, as C
  before C23 takes no declaration there.
- **Temporaries with destructors** (`t_life2.cpp`, `String (...)`,
  `transaction (...)`): destroyed at the end of their full expression, the
  last made first: after an expression statement (braced, so that an `if`
  without braces keeps them), after a declaration, and after a `return`'s
  value is kept and before the function's own objects. Refused: in a branch
  of `?:`, `&&` or `||` (made only sometimes), in a condition, or in a
  global's value.
- **An implicit constructor that cannot be made** is an error only when
  it is used: `RPL_TABLE_LIST`'s member `table_def` has no default
  constructor, and nothing builds an `RPL_TABLE_LIST` by default.
- **`new (args) K[n]` and a class's own `operator new[]`** (`t_new2.cpp`,
  `new (thd->mem_root) Copy_field[n]`): the storage from that operator,
  each element built by the default constructor (`__c4x_build_vec` in the
  runtime). As the Itanium ABI says, a cookie of 4 bytes (the count) comes
  first when the class has a destructor or its `operator delete[]` takes
  the size, as `Sql_alloc`'s does, so that the operator is asked for what
  g++ asks for. `delete[]` of such a class is still refused.
- **Member function templates of a class** (`t_mtmpl1.cpp`,
  `THD::binlog_prepare_pending_rows_event`): declared in the class and
  defined outside it, made where another member function calls them, with
  the parameter deduced from the arguments: a member function
  `f_I<args>_E` of the class, static in each unit. Not yet: one defined in
  its class, or called on another object.
- **Local classes with member functions** (`sql_insert.cc`'s `MY_HOOKS`,
  with virtuals): the struct, prototypes and vtable go before the function
  at file scope, the bodies after it.
- Friend functions are declared at file scope after their class, as g++'s
  old friend injection had it (`stringcmp`, `rb_delete_fixup`); `while (T
  *x = e)`; a `?:` of two lvalues of one class is an lvalue; a class's own
  unary `operator&` (`Write_on_release_cache`); the address of an
  overloaded function, chosen by the function pointer it is assigned to;
  a member function pointer as a static initializer
  (`Arg_comparator::comparator_matrix`); a nested class's member functions
  see the enclosing class's names; enumerators of two classes' enums with
  one name (each event's `TYPE_CODE`); `T ()` of a type not a class, 0 as
  a T (`my_thread_id ()`).
- `mysql/config.h` gained three C4IX fallbacks: `finite` as `isfinite`,
  `difftime` as a subtraction, and MySQL's own `pthread_kill` stand-in for
  systems without it (a thread is not interrupted by a signal; for the
  step that runs `mysqld`).

`mysql-units.sh -translate -c4ix`: 135 of 135 units translate (X2a left
79). Blood's C is unchanged but for `label: ;` where a label stands before
a declaration.

### X3: every MySQL unit compiles, with gcc and with c4lc (2026-12-28)

`mysql-units.sh -compile -c4ix`: gcc `-m32` and c4lc (`-fno-builtin`, as
C4IX's programs are built) compile what c4cxx writes for each of the 135
units. 135 of 135 units compile (X2b left them translated only; with gcc first stopped at `typedef char bool`, then c4lc took 15 minutes a unit). Blood's C changes only by `struct X;` declarations before first uses.

What it took, each with a program in `tests/` (`t_x3a`, `t_x3b`, `t_tmpl2`,
`t_nest1`):

- **c4lc's preprocessor took time quadratic in `# N "file"` markers**:
  each marker moved the line numbers of every token to the end of the
  file, and c4cxx writes one before most declarations. It now stops at the
  next marker, whose own delta comes from its own line, so the lines come
  out the same (Blood's 80 units' objects, plain and `-g`, and a C corpus
  are the same bytes). sql_db.cc's C took 15 minutes and takes 15 seconds;
  8,000 markers 75 s and now 2.6 s.
- **Nested types of one name in several classes** (`Item::Type`,
  `Statement::Type`; `Field`'s and others'), which C has at file scope: the
  first keeps its name, as Watcom-era code wants, the others are
  `Class__name`; each class's members, prototypes and inline bodies are
  typed in its own scope first, and `X::Inner` looks in X. A struct first
  named in a member without its body is declared where the class is, and a
  struct first named in a friend's parameters is declared before it (C
  would scope it to the prototype). A class template's nested types and
  typedefs are each instance's (`Queue_I..._E__queue_item`).
- **Member function pointers**: compared (`==`, `!=`, against 0), set to
  0, and in static tables; the virtual bit moved from `f` to `adj`'s low bit
  (the Itanium ABI's ARM variant), as C does not promise functions even
  addresses: gcc `-O0` put one at an odd one, and a call through it crashed.
  A data member pointer's null is -1.
- C wants or c4lc wants: a const member initialized through a cast; an
  array of a struct not yet complete declared when the struct is (or as
  `char[]`, cast at each use, when the unit never completes it); a typedef
  of an array of unknown size left out and its declarations written out; a
  `long long` constant in an initializer as its value; a `long long` or a
  floating value made a `bool` through a cast; a virtual function returning
  a function pointer through a typedef of the return type; `B::m` reaching
  the base's `m` past a derived class's own.
- `mysql/config.h`: `HAVE_BOOL` (configure's C++ test, which the C-only run
  in C4IX could not make), and no `HAVE_ALLOCA`: c4lc makes an alloca only
  where its size can be worked out ahead of the statement, and MySQL's own
  fallback is `my_malloc`.

### X6: link-once code, `-flinkonce` (2026-12-29)

What every unit that uses it makes, the same in each -- inline member and
free functions, the instances of class and function templates (their
members defined outside the class too), member templates' instances,
implicit copy constructors and key-less vtables -- has been `static` in
each unit: right, and one copy per unit. With `-flinkonce` it is weak
(`__attribute__((weak))`), and c4rlink keeps one (docs/c4lc-design.md
13.2: the first that is not weak, else the first; every unit's calls and
vtable words moved to it), as ld does gcc's. A function's attribute is on a
prototype written before its definition (gcc takes none after a
definition's parameters, c4lc none before its type); data's before its
name. A local class's code stays static (another unit's local class of the
name is another class), and so do thunks, whose names are numbered in each
unit, and deleting destructors.

The flag is off by default: Blood's C is as before. `tests/l_once/` (three
units sharing a header of each kind, `l_*/` runs with `-flinkonce`) prints
as g++'s does; linked, 5,733 bytes against 9,231 static, 22 functions kept
against 50, 35 weak copies given way. `mysql-units.sh -compile -c4ix` with `C4CXX_FLAGS=-flinkonce`: 135 of 135.

## Files

| file | what |
|---|---|
| `c4cxx.h` | tokens, files, the preprocessor's interface, utilities |
| `ast.h` | the syntax tree: `Spec` and declarator chains, statements, expressions |
| `lex.c` | text to preprocessing tokens: line splices (CR LF too), comments, pp-numbers, prefixed literals, C++'s `::` `.*` `->*` |
| `pp.c` | the preprocessor. Macros by Prosser's algorithm (hidesets). Stringize, paste, variadic (named, GNU comma). `#if` with `defined`, in intmax_t and uintmax_t as c4lc's and c4fc's (64 bits, unsigned kept track of, an operand that is not evaluated may divide by zero). Includes found as c4lc finds them. `#pragma` passed through. `__c4_inttypes__` predefined, and `__cplusplus` for C++ |
| `parse.c` | C to the tree, with typedef names tracked by scope; K&R definitions, bit-fields, designated initializers, compound literals, attributes kept as their tokens. C++: class bodies, qualified names, constructors and init lists, references, default arguments, `X x (args)`, `extern "C"`, `new`/`delete`, functional casts. X1: templates kept as their tokens and template-ids, class scopes, the named casts, pointers to members, placement new, the unnamed namespace, `using` in a class, gcc's statement expressions and asm |
| `types.h`, `types.c` | C's types, their layout (gcc -m32's), conversions, and their names as C |
| `sema.c` | scopes, tags, `#pragma pack`, declarations to types, expression types, constant folding. C++ (M3): classes and their scopes, member calls, constructors, destructors and their cleanups, references, default arguments, a unit's initializer. M4: mangling and overloads. M5: bases, vtables, `new` and `delete` |
| `rt/libc4cxx.c` | the runtime c4cxx's C calls: `__c4x_new`, `__c4x_delete`, their arrays, `__c4x_pure` (outside `src/c4cxx/*.c`, which is c4cxx itself) |
| `test-types.sh` | the gcc oracle for types (`run-corpora.sh -T`) |
| `emit.c` | the tree to C: declarators from their chains, expressions with the parentheses precedence needs, `# N "file"` markers so that c4lc's `-g` lines are the source's |
| `main.c` | the driver |
| `test-same.sh`, `run-corpora.sh` | the c4lc oracle and its corpora (`make test-c4cxx`) |
| `c4odiff.py` | which functions and data differ between two objects |
| `test-cxx.sh` | C++ programs against g++ (gcc and c4lc), and what c4cxx refuses |
| `blood-b0.sh`, `b0/rand.c` | B0 for both Blood tests: c4-Blood's host build with globals in the source's order and Watcom's `rand` |
| `blood-c4lc.sh` | M7's test: Blood built by c4 alone plays its demo loop on the bare machine, under C4DOS and in C4IX, against the host build (`make test-c4cxx-blood-c4lc`) |
| `blood-oracle.sh` | M6's oracle: Blood from c4cxx's C by gcc against c4-Blood's host build, frame for frame, and the sizes (`make test-c4cxx-blood`) |
| `blood-units.sh` | Blood's C++ units through c4cxx (`-parse` by default; `-compile` with Watcom's layouts, then gcc and c4lc) |
| `mysql-units.sh` | MySQL 5.1.73's 135 C++ units: `-gxx` (g++ `-m32`, the oracle), `-parse` (default), `-translate`, `-compile` (then gcc and, with `-c4ix`, c4lc); glibc's headers or `-c4ix` C4IX's. `MYSQL_DIR` is MySQL's source, `MYSQL_GEN` holds `lex_hash.h` (`make test-c4cxx-mysql`) |
| `mysql-r0.sh` | R0: MySQL built natively by gcc and g++ `-m32` without a C++ library, and mysql-test-run on it (`build`, `mtr`, `quick`) |
| `mysql/` | for both: `config.h` and `mysql_version.h` from MySQL's configure inside C4IX, `units.txt`, `quick.txt`, `cxxinc/new` (placement new), `shim/` (the curses declarations `client/mysql.cc` needs), `termcap-stub.c` |
| `tests/` | the preprocessor's cases, with their output (checked against gcc -E); `t_*.cpp` programs, `m_*/` programs of several units, `e_*.cpp` refusals, `p_*.cpp` programs only parsed, and `rt-gxx.cpp` (g++'s runtime) for `test-cxx.sh` |
