// expect: virtual base classes are not supported
struct A { int a; };
struct B : virtual A { int b; };
