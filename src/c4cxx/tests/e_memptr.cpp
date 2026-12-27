// expect: pointers to members are parsed but not supported yet
struct SV { unsigned long a; };
unsigned long SV::*p = &SV::a;
