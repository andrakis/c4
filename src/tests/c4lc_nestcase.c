// c4lc_nestcase.c -- case and default labels in blocks inside their
// switch's body (c4lc-design 14.39): C allows a label anywhere in the
// switch's statement, as Duff's device has it. SQLite's amalgamation is
// written so. gcc wrote the golden (c4lc-nestcase.txt).
int duff(char *to, char *from, int count) {
  int n = (count + 7) / 8;
  switch (count % 8) {
  case 0: do { *to++ = *from++;
  case 7:      *to++ = *from++;
  case 6:      *to++ = *from++;
  case 5:      *to++ = *from++;
  case 4:      *to++ = *from++;
  case 3:      *to++ = *from++;
  case 2:      *to++ = *from++;
  case 1:      *to++ = *from++;
          } while (--n > 0);
  }
  return count;
}
// a case in an if's block, a default in a nested block, two labels in a
// row, and one just before the closing brace
int classify(int v, int flag) {
  int r = 0;
  switch (v) {
  case 1:
    r = 10;
    if (flag) {
  case 2:
      r = r + 2;
      break;
    }
    r = r + 1;
    break;
  case 3:
    {
      r = 30;
      {
  case 4:
  case 5:
        r = r + 5;
      }
    }
    break;
    {
  default:
      r = -1;
    }
    break;
  case 6:
    while (flag) {
      r = r + 6;
      flag = flag - 1;
  case 7:
      r = r + 100;
    }
    break;
  case 8:
    if (flag) {
      r = 8;
  case 9:
    }
    r = r + 1000;
  }
  return r;
}
// a switch nested in a nested block, with nested labels of its own, and
// the outer one's labels around it
int nested(int a, int b) {
  int r = 0;
  switch (a) {
  case 0:
    r = 1;
    {
      switch (b) {
      case 0:
        r = r + 10;
        if (b == 0) {
      case 1:
          r = r + 20;
        }
        break;
        {
      default:
          r = r + 40;
        }
      }
  case 1:
      r = r + 100;
    }
    break;
  }
  return r;
}
int main() {
  char src[20], dst[20];
  int i, k;
  for (i = 0; i < 20; i++) { src[i] = 'a' + i; dst[i] = '.'; }
  for (k = 1; k <= 17; k = k + 4) {
    for (i = 0; i < 20; i++) dst[i] = '.';
    duff(dst, src, k);
    dst[19] = 0;
    printf("duff %d: %s\n", k, dst);
  }
  for (i = 0; i <= 10; i++)
    printf("classify %d: %d %d\n", i, classify(i, 0), classify(i, 2));
  for (i = 0; i < 3; i++)
    printf("nested %d: %d %d %d\n", i, nested(i, 0), nested(i, 1), nested(i, 2));
  return 0;
}
