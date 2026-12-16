// c4lc_ppnum.c -- preprocessing numbers (C 6.4.8, c4lc-design 14.20): a digit
// and all the letters, digits, _ and . after it are ONE token to the
// preprocessor, number or not, so ## takes 3des_tab whole (BearSSL's
// test_speed.c: STU(3des_tab_cbcenc)), # spells it whole, and a macro's
// name inside it is not that macro. What is left for the compiler must be a
// number. gcc wrote the golden (c4lc-ppnum.txt); any word size. Wants -P.
#define CAT(a, b) a ## b
#define XCAT(a, b) CAT(a, b)
#define CAT3(a, b, c) a ## b ## c
#define STR(x) #x
#define XSTR(x) STR(x)
#define NAME(x) speed_ ## x
#define ENTRY(x) { NAME(x), #x }
#define des BAD
#define _tab BAD
#define x2 BAD
#define e5 BAD
#define NIL

int speed_des3() { return 1; }
int speed_3des_tab_cbcenc() { return 2; }
int speed_3des_tab_cbcdec() { return 3; }
int speed_128_big() { return 4; }
int speed_0x2g() { return 5; }
int speed_1e5x() { return 6; }
int v1_2_3 = 123, _7seg = 7, a1b = 11, r2d2 = 22;

struct entry { int (*f)(); char *name; };
struct entry tab[] = {
  ENTRY(des3), ENTRY(3des_tab_cbcenc), ENTRY(3des_tab_cbcdec),
  ENTRY(128_big), ENTRY(0x2g), ENTRY(1e5x)
};

#if 0
3des 0x 1.2.3 08z 1e+x 0b12   // not numbers, and never asked to be
#endif

int main() {
  int i;
  for (i = 0; i < sizeof(tab) / sizeof(tab[0]); i++)
    printf("%d %s\n", tab[i].f(), tab[i].name);
  // no macro is looked for inside one
  printf("%s|%s|%s|%s\n", XSTR(3des), XSTR(1_tab), XSTR(0x2), XSTR(1e5));
  printf("%s|%s|%s|%s\n", STR(1.2.3), STR(3 des), STR(0x1F.a_b), STR(.5f_x));
  printf("%s|%s|%s\n", STR(1e+5x), STR(1E-3_y), STR(0x1p+2z));
  printf("%s|%s|%s\n", STR(1+2), STR(1 +2), STR(7-x));
  // pastes that make one, and go on to make something else of it
  printf("%s|%s|%s\n", XSTR(CAT(3, des)), XSTR(CAT3(1, _, 2)), XSTR(CAT(1., 2.3)));
  printf("%d %d %d %d\n", CAT(v, 1_2_3), CAT3(_, 7, seg), CAT(a, 1b), CAT(r, 2d2));
  // pastes that make numbers
  printf("%d %d %d %d\n", CAT(1, 2), CAT(0x, 1F), CAT(0, 17), CAT3(1, 0, 24));
  printf("%d %d %d\n", (int)CAT(12, UL), (int)XCAT(0x7, fU), XCAT(3, NIL));
  // numbers stay numbers, their neighbours their neighbours'
  i = 3; printf("%d %d %d %d\n", 1+2, i-1, 0x1F-1, 10L-(int)2u);
#if CAT(1, 0) == 10 && 0x10 == 16 && 10UL > 9
  printf("if ok\n");
#endif
  return 0;
}
