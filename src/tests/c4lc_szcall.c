// c4lc_szcall.c -- sizeof of a call in a constant expression (c4lc-design
// 14.37): the size of what the function returns, the call not made.
// PostgreSQL without _Static_assert checks its list macros' types so: its
// StaticAssertStmt fallback puts sizeof (dlist_tail_node (...)) in a
// bit-field's width. The macros are written out as they expand
// (test-c4lc-vla compiles without -conforming, which expands no
// function-like macro). gcc wrote the golden (c4lc-szcall.txt).
typedef struct node { struct node *prev, *next; } node;
typedef struct head { node head; } head;
typedef struct item { int key; node link; } item;
int calls;
node *tail_node(head *h) { calls = calls + 1; return h->head.prev; }
short narrow(void) { calls = calls + 1; return 7; }
double wide(int x) { calls = calls + 1; return x; }
int main() {
  item a;
  head h;
  item *got;
  int sizes[sizeof(narrow()) + sizeof(tail_node(&h))];
  char bare[sizeof tail_node (&h) + sizeof narrow ()];
  a.key = 42;
  h.head.prev = &a.link; h.head.next = &a.link;
  // ilist.h's dlist_container (item, link, tail_node (&h)), as c.h's
  // StaticAssertStmt fallback expands it
  got = (((void) sizeof(struct { int static_assert_failure : (sizeof(tail_node(&h)) == sizeof(node *)) ? 1 : -1; })),
         ((void) sizeof(struct { int static_assert_failure : (sizeof(((item *) 0)->link) == sizeof(node)) ? 1 : -1; })),
         ((item *) ((char *) (tail_node(&h)) - (int) &((item *) 0)->link)));
  printf("container: %d, calls %d\n", got->key, calls);
  // ... with a member, a local and & instead of the call
  got = (((void) sizeof(struct { int static_assert_failure : (sizeof(h.head.prev) == sizeof(node *)) ? 1 : -1; })),
         ((void) sizeof(struct { int static_assert_failure : (sizeof(&h.head) == sizeof(node *)) ? 1 : -1; })),
         ((void) sizeof(struct { int static_assert_failure : (sizeof(a) == sizeof(item)) ? 1 : -1; })),
         ((item *) ((char *) (h.head.prev) - (int) &((item *) 0)->link)));
  printf("member: %d\n", got->key);
  printf("in a width: %d\n", (int) (sizeof(struct { int w : sizeof(narrow()) == sizeof(short) ? 3 : 1; }) == sizeof(int)));
  printf("array sized by calls: %d elements, calls %d\n", (int) (sizeof(sizes) / sizeof(sizes[0])) == (int) (sizeof(short) + sizeof(node *)), calls);
  printf("sizeof(wide(1)) == sizeof(double): %d\n", (int) (sizeof(wide(1)) == sizeof(double)));
  {
    // an operator's result: PostgreSQL's pg_atomic macros, sizeof (a + b)
    unsigned long long u = 1;
    int i = 2;
    char *cp = 0;
    printf("operators: %d %d %d %d\n",
      (int) (sizeof(struct { int w : (sizeof(u + i) == sizeof(unsigned long long)) ? 3 : -1; }) == sizeof(int)),
      (int) (sizeof(struct { int w : (sizeof(cp + i) == sizeof(char *)) ? 3 : -1; }) == sizeof(int)),
      (int) (sizeof(struct { int w : (sizeof(i < 2) == sizeof(int)) ? 3 : -1; }) == sizeof(int)),
      (int) (sizeof(struct { int w : (sizeof(wide(1) * 2) == sizeof(double)) ? 3 : -1; }) == sizeof(int)));
  }
  // without parentheses (14.48): sizeof f (x) names f (x) as sizeof (f (x))
  printf("bare: %d %d %d, calls %d\n", (int) sizeof bare == (int) (sizeof(node *) + sizeof(short)),
    (int) (sizeof(struct { int w : sizeof tail_node (&h) == sizeof(node *) ? 3 : -1; }) == sizeof(int)),
    (int) (sizeof wide (2) == sizeof(double)), calls);
  printf("calls made: %d\n", calls);
  return 0;
}
