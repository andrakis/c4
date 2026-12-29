// c4lc_szbare.c -- sizeof f (x) is sizeof (f (x)) (c4lc-design 14.48):
// test-c4lc-vla compiles this with -P and again with -P -D SZ_PAREN=1, at
// 32 and 64 bits, and the two objects must be the same bytes. Before, the
// bare form's array was a VLA: its scan went on into the call's arguments.
typedef struct node { struct node *prev, *next; } node;
typedef struct head { node head; } head;
node *tail_node(head *h) { return h->head.prev; }
#ifdef SZ_PAREN
#define SZ(f, x) sizeof (f (x))
#else
#define SZ(f, x) sizeof f (x)
#endif
static char g[SZ(tail_node, 0)];
int sized(void) {
  head h;
  char s[SZ(tail_node, &h)];
  int k[2][SZ(tail_node, &h)];
  return (int) (sizeof s + sizeof k + sizeof g);
}
