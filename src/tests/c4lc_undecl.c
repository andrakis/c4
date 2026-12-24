// c4lc_undecl.c -- a call to a function declared nowhere (c4lc-design
// 14.32): every compiler of the tree refuses it (c4lc by name), so no call is
// compiled with a guessed type (an lseek's 64-bit answer cut to an int)
int main() {
    return not_declared_anywhere(1, 2);
}
