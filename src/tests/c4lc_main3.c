/* c4lc_main3.c -- main with a third parameter (c4lc-design 14.55): c4lc
   warns, as main is called with argc and argv only. The program is never
   run: test-c4lc compiles it for the warning. */
int main(int argc, char **argv, char **env)
{
    return argc + (argv != 0) + (env != 0);
}
