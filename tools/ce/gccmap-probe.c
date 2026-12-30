/* gccmap-probe.c -- test-gcc-maps' probe (plan-cegcc C0): gcc's C4 target's
   source maps. A line marked r makes code at -O0 and must have a row there.
   A static the optimiser inlines, one it keeps, one it clones, a macro, a
   for, a switch, a while. */
#define TWICE(x) ((x) + (x))

static int small(int v)
{
    return v * 3 + 1;                       /* r */
}

static int __attribute__((noinline)) kept(int v)
{
    int r = 0;                              /* r */
    if (v > 10)                             /* r */
        r = v - 10;                         /* r */
    else
        r = v + 10;                         /* r */
    return r;                               /* r */
}

/* called with a constant: a candidate for gcc's constant-propagated clone */
static int __attribute__((noinline)) scale(int v, int k)
{
    int t = v * k;                          /* r */
    while (t > 1000)                        /* r */
        t = t / 2;                          /* r */
    return t + k;                           /* r */
}

int sum(int n)
{
    int s = 0;                              /* r */
    for (int i = 0; i < n; i++)             /* r */
        s += small(i);                      /* r */
    return s;                               /* r */
}

int pick(int k)
{
    switch (k) {                            /* r */
    case 1: return 10;                      /* r */
    case 2: return TWICE(k);                /* r */
    case 3: return kept(k);                 /* r */
    case 7: return 70;                      /* r */
    case 8: return small(k);                /* r */
    default: return -1;                     /* r */
    }
}

int main(void)
{
    int a = sum(5);                         /* r */
    int b = pick(3) + scale(a, 7);          /* r */
    return a + b + scale(b, 7);             /* r */
}
