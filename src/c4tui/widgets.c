// c4tui widgets: the check list, radio marks, a choice, a progress bar
// and wrapped text -- the pieces of an installer's screens -- and their
// test (make test-c4tui).
//
//   C4DOS:  ./c4m load-c4r.c -- c4tui-widgets.c4r          (keys: the tty)
//   C4IX:   c4tui-widgets [-k KEYS]                         (-D TUI_C4IX)
//
// -k: the keys as if typed, '^' for ESC, '|' Enter, '~' Tab (tui_feed), the
// terminal left as it is: the test's way on C4IX, where a test has no tty.
//
// Up/Down move, Space ticks, Left/Right fold and open a group, Tab moves
// to the screen size, whose Left/Right change it; V the versions list,
// with D its default; P runs the progress bar; Esc ends, saying what was
// chosen.
#include "c4tui.c"

int A_DESK, A_WIN, A_SEL, A_DIM, A_STAT, A_BAR;
int comps, vers;          // the two check lists
int sizes[4];
int nsize, focus, which;  // focus 0 the list, 1 the size; which 0 components, 1 versions
char *desc[16];
char *vdesc[5];

void screen () {
  int cl, sel, y;
  char *d;
  cl = which ? vers : comps;
  tui_cls(A_DESK);
  tui_window(1, 1, 78, 22, which ? " How it boots " : " What to install ", A_WIN);
  tui_cl_draw(cl, 3, 3, 74, 11, focus == 0, A_WIN, A_SEL, A_DIM);
  y = 15;
  tui_text(4, y, "Screen size:", A_WIN);
  tui_choice(17, y, 16, (char *)sizes[nsize], focus == 1 ? A_SEL : A_WIN);
  tui_fill(2, 16, 76, 1, '-', A_WIN);
  sel = ((int *)cl)[TUI_CL_SEL];
  d = which ? vdesc[sel] : desc[sel];
  tui_wrap(4, 17, 72, 4, d ? d : "", A_WIN);
  tui_fill(0, 24, 80, 1, ' ', A_STAT);
  tui_text(1, 24, "Space tick  Left/Right fold  Tab size  V versions  D default  P progress  Esc", A_STAT);
}

void progress () {
  int i, blk, pct;
  blk = tui_save(10, 9, 61, 6);
  tui_window(10, 9, 60, 5, " Installing ", A_WIN);
  tui_shadow(10, 9, 60, 5);
  i = 0;
  while (i <= 4) {
    pct = tui_progress(12, 11, 46, i * 4500, 18000, A_WIN, A_BAR);
    tui_num(60, 11, pct, A_WIN); tui_text(63, 11, "% ", A_WIN);
    tui_flush();
    ++i;
  }
  tui_restore(blk);
}

void said (int cl, char *what) {
  int i, n;
  char t[12]; char *e;
  tui_out(what);
  n = ((int *)cl)[TUI_CL_N];
  i = 0;
  while (i < n) {
    e = tui_putn_buf(t, tui_cl_get(cl, TUI_CL_STATE, i)); *e = 0;
    tui_out(" "); tui_out(t);
    ++i;
  }
  tui_out("\n");
}

int main (int argc, char **argv) {
  int k, r;

  tui_out("c4tui widgets: begin\n");
  if (argc > 2 && argv[1][0] == '-' && argv[1][1] == 'k') tui_noraw = 1;
  tui_init(80, 25);
  if (argc > 2 && argv[1][0] == '-' && argv[1][1] == 'k') tui_feed(argv[2]);
  A_DESK = tui_attr(TUI_LGREY, TUI_BLUE);
  A_WIN  = tui_attr(TUI_WHITE, TUI_BLUE);
  A_SEL  = tui_attr(TUI_BLACK, TUI_CYAN);
  A_DIM  = tui_attr(TUI_LGREY, TUI_BLUE);
  A_STAT = tui_attr(TUI_BLACK, TUI_LGREY);
  A_BAR  = tui_attr(TUI_YELLOW, TUI_BLUE);
  sizes[0] = (int)"800 x 600"; sizes[1] = (int)"1024 x 768";
  sizes[2] = (int)"1280 x 720"; sizes[3] = (int)"1920 x 1080";
  nsize = 1; focus = 0; which = 0;

  comps = tui_cl_new(12);
  tui_cl_set(comps, 0, "System (required)", 0, 1, TUI_CL_DIM, "48 MB");
  tui_cl_set(comps, 1, "Desktop", 0, 1, 0, "12 MB");
  tui_cl_set(comps, 2, "Services", 0, 0, TUI_CL_GROUP, 0);
  tui_cl_set(comps, 3, "SSH server (Dropbear)", 1, 1, 0, "1 MB");
  tui_cl_set(comps, 4, "on at boot", 2, 0, 0, 0);
  tui_cl_set(comps, 5, "FTP server", 1, 0, 0, "-");
  tui_cl_set(comps, 6, "Games", 0, 0, TUI_CL_GROUP, 0);
  tui_cl_set(comps, 7, "3D", 1, 0, TUI_CL_GROUP | TUI_CL_CLOSED, 0);
  tui_cl_set(comps, 8, "Quake (shareware)", 2, 1, 0, "19 MB");
  tui_cl_set(comps, 9, "Doom (shareware)", 2, 0, 0, "5 MB");
  tui_cl_set(comps, 10, "Tyrian (needs your own data)", 1, 0, TUI_CL_DIM, "-");
  tui_cl_set(comps, 11, "Notes", 0, 0, TUI_CL_NOBOX, 0);
  tui_cl_sync(comps);
  desc[0] = "The system itself: the kernel, the shell, the programs every install has.";
  desc[1] = "The desktop: windows, the Go menu, the Terminal, the settings.";
  desc[2] = "Servers, each on at boot or not.";
  desc[3] = "Dropbear: log in from another machine with ssh, copy files with scp and sftp. Its host key is made when it is installed, so the first boot has it.";
  desc[4] = "Started by /etc/rc at every boot.";
  desc[6] = "Games, in groups.";
  desc[7] = "The 3D games: Quake, Doom.";
  desc[8] = "Quake: the 1996 shooter, its shareware episode.";
  desc[10] = "Tyrian is the program only: its data is not on the CD.";
  desc[11] = "A row that is only text.";

  vers = tui_cl_new(4);
  tui_cl_set(vers, 0, "Versions in the menu", 0, 0, TUI_CL_GROUP, 0);
  tui_cl_set(vers, 1, "Desktop, every processor", 1, 1, 0, 0);
  tui_cl_set(vers, 2, "Text console", 1, 1, 0, 0);
  tui_cl_set(vers, 3, "Hypervisor", 1, 0, 0, 0);
  tui_cl_sync(vers);
  tui_cl_marks(vers, 1);
  ((int *)vers)[TUI_CL_SEL] = 1;
  vdesc[1] = "The desktop, on every processor the PC has.";
  vdesc[2] = "A text console: the shell on the PC's screen and COM1.";
  vdesc[3] = "c4pc's hypervisor: machines in /vm.";

  screen();
  tui_flush();
  while (1) {
    k = tui_key();
    if (k == TUI_ESC) break;
    if (k == TUI_TAB) focus = 1 - focus;
    else if (focus == 1) {
      if (k == TUI_LEFT && nsize > 0) --nsize;
      if (k == TUI_RIGHT && nsize < 3) ++nsize;
    } else {
      r = tui_cl_key(which ? vers : comps, k, 11);
      if (r == TUI_CL_NOTMINE) {
        if (k == 'v' || k == 'V') which = 1 - which;
        if ((k == 'd' || k == 'D') && which) {
          // the default is in the menu: D ticks it too
          r = ((int *)vers)[TUI_CL_SEL];
          if (r > 0) { tui_cl_marks(vers, r); tui_cl_put(vers, TUI_CL_STATE, r, 1); tui_cl_sync(vers); }
        }
        if (k == 'p' || k == 'P') progress();
      }
    }
    // the SSH server off: not on at boot either
    if (!tui_cl_get(comps, TUI_CL_STATE, 3)) tui_cl_put(comps, TUI_CL_STATE, 4, 0);
    screen();
    tui_flush();
  }
  tui_end();
  said(comps, "c4tui widgets: components");
  said(vers, "c4tui widgets: versions");
  tui_out("c4tui widgets: size "); tui_out((char *)sizes[nsize]);
  tui_out(", default "); r = ((int *)vers)[TUI_CL_MARK];
  tui_out(r == 1 ? "1" : (r == 2 ? "2" : "3"));
  tui_out("\nc4tui widgets: end\n");
  return 0;
}
