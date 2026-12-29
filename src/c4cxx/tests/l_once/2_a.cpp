// 2_a.cpp -- l_once: see once.h
#include "once.h"

int from_a (int x)
{
	Square s (x);
	Shape *p = &s;
	Box<int> b (x);
	Holder h = { Name ("a"), x };
	Holder h2 = h;
	return p->area () + p->twice () + b.add (x) + biggest (x, 10) + squared (x) + h2.k;
}
