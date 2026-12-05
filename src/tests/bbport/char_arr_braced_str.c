static const char m[] = { "ab\0" "cd\0" };
int main() { printf("braced %d %s %s\n", (int)sizeof m, m, m + 3); return 0; }
