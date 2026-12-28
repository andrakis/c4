// t_life1.cpp -- X2b: goto out of scopes with objects to destroy, as
// MySQL's `goto err;` leaves blocks holding Strings: each object of the
// scopes left destroyed, last first, before the jump; a jump inside one
// scope destroys nothing; a jump back destroys what was made since the label
extern "C" int printf (const char *, ...);

static int log_n;
struct String
{
	int id;
	String (int i) : id (i) { printf ("%d String %d\n", ++log_n, id); }
	~String () { printf ("%d ~String %d\n", ++log_n, id); }
};

static int work (int fail)
{
	String a (1);
	{
		String b (2);
		for (int i = 0; i < 3; i++) {
			String c (10 + i);
			if (fail && i == 1)
				goto err;
		}
		{
			String d (3);
			if (fail == 2)
				goto err;
			goto ok;
		}
	ok:
		printf ("%d ok\n", ++log_n);
	}
	return 0;
err:
	printf ("%d err\n", ++log_n);
	return 1;
}

static int again ()
{
	int n = 0;
	String keep (5);
retry:
	String t (100 + n);
	if (++n < 3)
		goto retry;
	return n;
}

int main ()
{
	printf ("work %d\n", work (0));
	printf ("work %d\n", work (1));
	printf ("again %d\n", again ());
	return 0;
}
