// c4fc_oddalign.c -- data after odd-sized objects. c4lc lays out every
// global first and the functions' strings and tables follow in the same
// buffer, straight after the last global, on a word only where a table
// or an L"..." needs one (c4lc-gen's g:dstr, g:dalign); c4fc's region 2
// starts there too (emit.f, R2-PLACE). Before that c4fc started it on a
// word, and an object with `char d[17]` and a string in a function came
// out 7 bytes longer than c4lc's (src/c4ix/mmap.c, 2026-12-23). c4fc
// must make c4lc's object of this, byte for byte, -O and not, and both
// must print
// "oddalign 0123456789abcdef xy 5 abcd 7 lit 3 9 w 36 hi 17 3 5 2"
struct five { char c[5]; };

static char digits[17] = "0123456789abcdef";
int after = 5;
struct five f5 = { "abcd" };
static char three[3] = "xy";
char odd[3];
struct five g5;
char tail[17];
int last;

// a jump table, on a word, among strings that are not
static char *name(int k) {
	switch (k) {
	case 0: return "zero";
	case 1: return "lit";
	case 2: return "two";
	case 3: return "three";
	case 4: return "four";
	case 5: return "five";
	default: return "many";
	}
}

// a local array from a template, on a word
static int sum(void) {
	int t[9] = { 1, 2, 3, 4, 5, 6, 7, 8, 0 };
	int i, s;
	s = 0;
	for (i = 0; i < 9; i++) s = s + t[i];
	return s;
}

int main() {
	int *w;
	w = L"w";
	odd[0] = 'h'; odd[1] = 'i'; odd[2] = 0;
	last = 9;
	printf("oddalign %s %s %d %s", digits, three, after, f5.c);
	printf(" %d %s %d %d", (int)sizeof(struct five) + 2, name(1), (int)sizeof(three), last);
	printf(" %c %d %s %d", w[0], sum(), odd, (int)sizeof(tail));
	printf(" %d %d %d\n", (int)sizeof(odd), (int)sizeof(g5), (int)(digits[2] - '0'));
	return 0;
}
