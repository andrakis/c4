// expect: function templates are parsed but not instantiated yet
template <class T> T id (T x) { return x; }
int f () { return id (3); }
