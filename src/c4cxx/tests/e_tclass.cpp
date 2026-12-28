// expect: class templates are parsed but not instantiated yet
template <class T> struct Box { T v; };
Box<int> b;
