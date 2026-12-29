// 1_main.cpp -- l_once: see once.h
#include "once.h"

int main ()
{
	Square s (3);
	Shape *p = &s;
	Box<int> b (5);
	Holder h = { Name ("held"), 1 };
	Holder h2 = h;
	printf ("main %s %d %d\n", p->kind (), p->area (), p->twice ());
	printf ("box %d %d %d %s\n", b.get (), b.add (2), biggest (4, 9), h2.n.s);
	printf ("a %d b %d squared %d\n", from_a (2), from_b (3), squared (7));
	return 0;
}
