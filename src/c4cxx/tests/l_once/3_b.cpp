// 3_b.cpp -- l_once: see once.h
#include "once.h"

int from_b (int x)
{
	Square s (x);
	Shape &r = s;
	Box<long> b (x);
	Holder h = { Name ("b"), x };
	Holder h2 = h;
	return r.area () + (int) b.add (1) + biggest (x, 1) + squared (x + 1) + h2.k + (r.kind ()[0] == 's');
}
