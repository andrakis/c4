// c4sp: interned atoms
//
// A global id <-> name table so atom comparison is an integer compare.
// The table stores plain malloc'd strings and no cell references, so the
// design rule in cell.h does not require it to be scanned by the collector.
//
// Growth is copy-into-bigger-arrays: realloc is broken under c4m
// (docs/internals.md 3.6), and plain malloc/free is all this needs.

char **atom_names;  // id -> nul-terminated name
int   *atom_lens;   // id -> name length
int    atom_count;
int    atom_cap;

// Name -> id, open addressed: each slot holds id + 1, 0 for empty. Ids
// are still handed out in interning order; this only finds them. It is
// not "only the reader" any more: compiled c4lc (c4sc) interns as it
// generates code, and a linear scan over every atom so far was 20% of
// all the cycles in compiling mmu.c or vfs.c on the board (2026-12-23).
// Without it (atom_hash 0, when its malloc failed) the scan still works.
int   *atom_hash;
int    atom_hcap;   // a power of two, at least twice atom_count

int atom_hash_of (char *s, int len) {
	int h, i;
	h = 5381;
	i = 0;
	while (i < len) { h = h * 33 + (s[i] & 255); ++i; }
	return h;
}

// Rebuild the index at hcap slots. Returns 0 on success; on failure the
// old index is kept.
int atom_rehash (int hcap) {
	int *nh;
	int  i, j;
	if (!(nh = malloc(hcap * sizeof(int)))) return 1;
	memset(nh, 0, hcap * sizeof(int));
	i = 0;
	while (i < atom_count) {
		j = atom_hash_of(atom_names[i], atom_lens[i]) & (hcap - 1);
		while (nh[j]) j = (j + 1) & (hcap - 1);
		nh[j] = i + 1;
		++i;
	}
	if (atom_hash) free((char *)atom_hash);
	atom_hash = nh;
	atom_hcap = hcap;
	return 0;
}

// Atoms interned by atoms_init, in this order, so the evaluator can compare
// against compile-time constants.
enum {
	A_NIL, A_TRUE, A_FALSE,
	A_QUOTE, A_IF, A_DEFINE, A_SET, A_LAMBDA, A_MACRO, A_FASTMACRO,
	A_BEGIN, A_NEXT, A_LOAD
};

// Intern a name (len bytes of s), returning its id.
int atom_intern (char *s, int len) {
	int i, k;
	char **nnames;
	int  *nlens;
	if (atom_hash) {
		i = atom_hash_of(s, len) & (atom_hcap - 1);
		while ((k = atom_hash[i])) {
			--k;
			if (atom_lens[k] == len && !memcmp(atom_names[k], s, len))
				return k;
			i = (i + 1) & (atom_hcap - 1);
		}
	} else {
		i = 0;
		while (i < atom_count) {
			if (atom_lens[i] == len && !memcmp(atom_names[i], s, len))
				return i;
			++i;
		}
	}
	if (atom_count == atom_cap) {
		atom_cap = atom_cap * 2;
		if (!(nnames = malloc(atom_cap * sizeof(int))) ||
		    !(nlens  = malloc(atom_cap * sizeof(int)))) {
			c4sp_error("out of memory growing atom table");
			return 0;
		}
		i = 0;
		while (i < atom_count) {
			nnames[i] = atom_names[i];
			nlens[i]  = atom_lens[i];
			++i;
		}
		free(atom_names); free(atom_lens);
		atom_names = nnames;
		atom_lens  = nlens;
	}
	atom_names[atom_count] = cs_strdup_len(s, len);
	atom_lens[atom_count]  = len;
	++atom_count;
	// Keep the index at most half full. Growing re-places every name, so
	// the new one is placed with them; otherwise it goes in the empty
	// slot the probe above stopped at.
	if (atom_hash) {
		if (atom_count + atom_count > atom_hcap) {
			if (atom_rehash(atom_hcap + atom_hcap)) {
				free((char *)atom_hash);   // no room: back to the scan
				atom_hash = 0;
				atom_hcap = 0;
			}
		} else atom_hash[i] = atom_count;
	}
	return atom_count - 1;
}

char *atom_name (int id) {
	if (id < 0 || id >= atom_count) return "?badatom?";
	return atom_names[id];
}

// Give the atom table back. Atom names are copied on intern, so each one
// owns its buffer.
void atoms_shutdown () {
	int i;
	i = atom_count;
	while (i--) if (atom_names[i]) free(atom_names[i]);
	if (atom_names) free((char *)atom_names);
	if (atom_lens)  free((char *)atom_lens);
	if (atom_hash)  free((char *)atom_hash);
	atom_names = 0;
	atom_lens = 0;
	atom_hash = 0;
	atom_count = 0;
	atom_cap = 0;
	atom_hcap = 0;
}

// Returns 0 on success.
int atoms_init () {
	atom_cap = 512;
	atom_count = 0;
	if (!(atom_names = malloc(atom_cap * sizeof(int))) ||
	    !(atom_lens  = malloc(atom_cap * sizeof(int)))) {
		printf("c4sp: cannot allocate atom table\n");
		return 1;
	}
	atom_hash = 0;
	atom_hcap = 0;
	atom_rehash(atom_cap + atom_cap);   // without it, the scan
	// Must match the A_* enum order above.
	atom_intern("nil", 3);
	atom_intern("true", 4);
	atom_intern("false", 5);
	atom_intern("quote", 5);
	atom_intern("if", 2);
	atom_intern("define", 6);
	atom_intern("set!", 4);
	atom_intern("lambda", 6);
	atom_intern("macro", 5);
	atom_intern("fastmacro", 9);
	atom_intern("begin", 5);
	atom_intern("next", 4);
	atom_intern("load", 4);
	return 0;
}
