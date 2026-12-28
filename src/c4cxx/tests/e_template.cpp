// expect: its template parameter 1 is not deduced
template <class T> T make (int n) { return (T) n; }
int f () { return make (3); }
