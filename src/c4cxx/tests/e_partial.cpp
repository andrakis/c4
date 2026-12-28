// expect: partial specializations are not supported
template <class T, class U> struct P { T t; U u; };
template <class T> struct P<T, int> { T t; };
