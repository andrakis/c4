#!/bin/bash
# test-c4ix-perl.sh -- perl built inside C4IX (plan-perl.md P6: make
# perl-built, .c4pc/built/perl/ix32) against the host's perl 5.40, byte for
# byte, in 32-bit C4IX (c4pc-host --mmu). Run alone: make test-c4ix-perl.
#
# 1. PostgreSQL 17's build scripts on its own sources (ports/postgres, when
#    it is checked out): genbki.pl on the catalog headers (postgres.bki, the
#    *_d.h headers and the rest), Gen_fmgrtab.pl on pg_proc.dat
#    (fmgroids.h, fmgrprotos.h, fmgrtab.c), and ecpg's check_rules.pl and
#    parse.pl on gram.y (preproc.y). Paths are relative, the same on both
#    sides.
# 2. A dozen small programs with known answers: sprintf of floats, sort,
#    regexes and their captures, local, die inside eval, sprintf("%vd"),
#    pack and unpack, sysopen, a pipe from ls, POSIX's strftime, and more.
# Both sides run with PERL_HASH_SEED=0 PERL_PERTURB_KEYS=0. C4IX's perl is
# the staged tree's, its library found by PERL5LIB (the tree sits on the
# test's disk, not in /usr). Every output and its status are compared.
set -u
IMAGES=${PERL_IMAGES:-src/c4bb/images}
ST=${PERL_STAGE:-.c4pc/built/perl/ix32}
W=.c4pc/test-perl
PG=ports/postgres
V=5.40.5
fail=0
for t in mke2fs debugfs; do command -v $t > /dev/null || { echo "  skip  perl (no e2fsprogs)"; exit 0; }; done
hv=$(perl -e 'printf "%vd", $^V' 2>/dev/null)
case $hv in 5.40.*) ;; *) echo "  skip  perl (the host's perl is ${hv:-missing}: the reference needs a perl 5.40)"; exit 0 ;; esac
[ -x $ST/usr/bin/perl ] || { echo "  FAIL  perl: no $ST/usr/bin/perl (make perl-built)"; exit 1; }
[ -d $ST/usr/lib/perl5/$V ] || { echo "  FAIL  perl: no $ST/usr/lib/perl5/$V"; exit 1; }
rm -rf $W && mkdir -p $W/d/pg/src/backend/utils $W/d/pg/src/backend/parser $W/d/pg/src/interfaces/ecpg $W/d/cases $W/d/lsdir
# 1. PostgreSQL's sources, what the three scripts read
pg=0
if [ -f $PG/src/backend/catalog/genbki.pl ] && [ -f $PG/src/interfaces/ecpg/preproc/parse.pl ]; then
  pg=1
  cp -r $PG/src/include $W/d/pg/src/include
  cp -r $PG/src/backend/catalog $W/d/pg/src/backend/catalog
  cp $PG/src/backend/utils/Gen_fmgrtab.pl $W/d/pg/src/backend/utils/
  cp $PG/src/backend/parser/gram.y $W/d/pg/src/backend/parser/
  cp -r $PG/src/interfaces/ecpg/preproc $W/d/pg/src/interfaces/ecpg/preproc
  # the catalog headers genbki.pl is given, as the catalog's Makefile lists them
  H=$(sed -n '/^CATALOG_HEADERS := /,/^$/p' $PG/src/include/catalog/Makefile | grep -o '[a-z_0-9]*\.h' | sed 's|^|../../pg/src/include/catalog/|' | tr '\n' ' ')
  MAJ=$(sed -n "s/^PACKAGE_VERSION='\([0-9]*\)\..*/\1/p" $PG/configure)
  [ -n "$H" ] && [ -n "$MAJ" ] || { echo "  FAIL  perl: the catalog headers or PostgreSQL's version not found in $PG"; exit 1; }
fi
# 2. the small programs
c() { cat > $W/d/cases/$1.pl; }
c floats << 'EOF'
printf("%.3f %e %g %.15g %s %s\n", 3.14159, 12345.678, 0.0001234, 1/3, 0.1 + 0.2, 1e21);
printf("%5.1f|%-8.2e|%+d|%x|%o|%b|%.0f|%.0f\n", 2.25, -0.000123, 42, 255, 8, 10, 0.5, 1.5);
print 7 / 2, " ", int(-7 / 2), " ", -7 % 3, " ", 2 ** 31, " ", 2 ** 0.5, " ", 10 / 3, "\n";
EOF
c sort << 'EOF'
my @n = (10, 9, 100, 1, 33, 2.5, -4);
print join(",", sort @n), "\n", join(",", sort { $a <=> $b } @n), "\n";
print join(",", reverse sort { lc($a) cmp lc($b) or $a cmp $b } qw(b A a C c B)), "\n";
my %h = (pear => 3, fig => 1, apple => 3, kiwi => 2);
print join(" ", map { "$_=$h{$_}" } sort { $h{$b} <=> $h{$a} || $a cmp $b } keys %h), "\n";
EOF
c regex << 'EOF'
my $s = "2027-01-01 key=value other = thing; x=1";
my ($y, $m, $d) = $s =~ /^(\d+)-(\d+)-(\d+)/;
print "$y/$m/$d\n";
my %kv = $s =~ /(\w+)\s*=\s*(\w+)/g;
print join(",", map { "$_:$kv{$_}" } sort keys %kv), "\n";
if ("John Smith" =~ /(?<first>\w+)\s+(?<last>\w+)/) { print "$+{last}, $+{first}\n" }
(my $t = "a1b22c333") =~ s/(\d+)/<@{[length $1]}>/g;
print "$t\n";
my $v = "hello world"; (my $n = $v) =~ tr/a-z//; print "", ($v =~ tr/o//), " ", ($v =~ tr/a-y/b-z/r), "\n";
print join("|", split /(,)/, "a,b,,c"), " ", scalar(my @p = split //, "abc"), "\n";
EOF
c local << 'EOF'
our $x = "global";
sub show { print "x is $x\n" }
sub inner { local $x = "local"; show() }
inner(); show();
my @stack;
{ local $_ = "topic"; push @stack, $_ }
print "@stack\n";
my $f = do { my $c = 0; sub { ++$c } };
$f->() for 1 .. 4; print $f->(), "\n";
EOF
c eval << 'EOF'
my $r = eval { die { code => 42 }; 1 };
print defined $r ? "lived\n" : "died: $@->{code}\n";
eval { die "plain\n" }; print "got: $@";
eval { my $z = 0; my $q = 1 / $z }; print "div: ", ($@ =~ /^Illegal division by zero/ ? "yes" : "no: $@"), "\n";
local $SIG{__DIE__} = sub { print "handler: $_[0]" };
eval { die "with handler\n" }; print "after: $@";
eval { eval { die "inner\n" }; print "inner caught: $@"; die "outer\n" }; print "outer caught: $@";
EOF
c vd << 'EOF'
printf("%vd %vd %s\n", "1.22.333", "\x{1}\x{2}\x{3}", sprintf("%vd", "1.2.3"));
printf("%*d|%-*s|%.*f\n", 6, 42, 5, "ab", 2, 3.14159);
print sprintf("%s has %d items, %05.1f%%", "list", 3, 7.25), "\n";
EOF
c pack << 'EOF'
my $b = pack("NnCa4A4Z*", 0xdeadbeef, 513, 65, "ab", "cd", "zed");
print unpack("H*", $b), "\n";
my @u = unpack("NnCa4A4Z*", $b); print join(",", @u), "\n";
print join(",", unpack("w*", pack("w*", 1, 128, 16384, 300000))), "\n";
print unpack("%32C*", "checksum me"), " ", unpack("%8b*", "\xff\x01"), "\n";
print join(",", unpack("(A2)*", "aabbccd")), " ", length(pack("x5")), " ", unpack("H*", pack("v V", 258, 16909060)), "\n";
EOF
c sysopen << 'EOF'
use Fcntl qw(O_WRONLY O_CREAT O_TRUNC O_RDONLY SEEK_SET);
sysopen(my $w, "out/sys.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644) or die "open: $!";
my $n = syswrite($w, "hello, sysopen\nsecond line\n"); close $w;
sysopen(my $r, "out/sys.txt", O_RDONLY) or die "open: $!";
sysseek($r, 7, SEEK_SET); sysread($r, my $buf, 7);
print "$n [$buf] ", -s "out/sys.txt", "\n";
open(my $fh, "<", "out/sys.txt") or die; my @l = <$fh>; print scalar(@l), " lines, last: $l[-1]";
EOF
c pipe << 'EOF'
open(my $p, "ls lsdir |") or die "pipe: $!";
my @f = <$p>; close $p; chomp @f;
print join(" ", @f), " (", scalar(@f), ") status $?\n";
my $out = `echo from backticks`; print $out;
open(my $q, "|-", "cat") or die; print $q "to cat\n"; close $q;
EOF
c posix << 'EOF'
use POSIX qw(floor ceil fmod strftime INT_MAX);
print floor(-2.5), " ", ceil(-2.5), " ", fmod(10, 3), " ", INT_MAX, "\n";
print strftime("%Y-%m-%d %H:%M:%S %j %a %b", gmtime(86400 * 365 + 3723)), "\n";
my @t = gmtime(1700000000); print join(",", @t), "\n";
EOF
c strings << 'EOF'
my $s = "The quick brown fox";
print lc($s), "|", uc($s), "|", ucfirst(lc("hELLO")), "|", lcfirst("ABC"), "\n";
print index($s, "quick"), " ", rindex($s, "o"), " ", substr($s, 4, 5), " ", scalar reverse("abc"), "\n";
substr($s, 0, 3) = "A"; print "$s ", length $s, "\n";
print join(",", map { sprintf "%03d", $_ } 1, 22, 333), " ", "ab" x 3, " ", join("", ("x") x 2), "\n";
print ord("A"), " ", chr(66), " ", sprintf("%c", 67), " ", join(",", unpack("C*", "AZ")), "\n";
EOF
c data << 'EOF'
use Data::Dumper; $Data::Dumper::Sortkeys = 1; $Data::Dumper::Indent = 1;
print Dumper({ list => [1, "two", 3.5], nested => { a => undef, b => \"ref" }, n => -0.5 });
use List::Util qw(sum max min first reduce shuffle);
print sum(1 .. 100), " ", max(3, 9, 2), " ", min(3, 9, 2), " ", first { $_ > 3 } (1, 5, 2, 8); print " ", reduce { $a * $b } 1 .. 10; print "\n";
sub fib { my $n = shift; $n < 2 ? $n : fib($n - 1) + fib($n - 2) } print fib(20), "\n";
EOF
c files << 'EOF'
mkdir "out/dir" or die; open(my $f, ">", "out/dir/a.txt") or die; print $f "one\ntwo\nthree\n"; close $f;
open($f, "<", "out/dir/a.txt") or die; local $/; my $all = <$f>; close $f;
print length($all), " ", ($all =~ tr/\n//), "\n";
rename "out/dir/a.txt", "out/dir/b.txt" or die; opendir(my $d, "out/dir") or die; print join(",", sort grep { !/^\./ } readdir $d), "\n";
print -e "out/dir/a.txt" ? "a still\n" : "a gone\n"; unlink "out/dir/b.txt"; rmdir "out/dir" or die "rmdir: $!"; print -d "out/dir" ? "dir\n" : "no dir\n";
EOF
: > $W/d/lsdir/alpha; : > $W/d/lsdir/beta; : > $W/d/lsdir/gamma
{
  echo 'cd /mnt/a || exit 1'
  echo 'PERL_HASH_SEED=0 PERL_PERTURB_KEYS=0; export PERL_HASH_SEED PERL_PERTURB_KEYS'
  echo 'mkdir -p out'
  if [ $pg = 1 ]; then
    echo 'mkdir -p out/genbki out/fmgr out/ecpg'
    echo "(cd out/genbki && perl ../../pg/src/backend/catalog/genbki.pl --include-path=../../pg/src/include/ --set-version=$MAJ $H) > out/genbki.log 2>&1; echo \"genbki \$?\" >> out/status"
    echo '(cd out/fmgr && perl -I ../../pg/src/backend/catalog ../../pg/src/backend/utils/Gen_fmgrtab.pl --include-path=../../pg/src/include/ ../../pg/src/include/catalog/pg_proc.dat) > out/fmgr.log 2>&1; echo "fmgr $?" >> out/status'
    echo 'E=../../pg/src/interfaces/ecpg/preproc'
    echo '(cd out/ecpg && perl $E/check_rules.pl --srcdir $E --parser ../../pg/src/backend/parser/gram.y && perl $E/parse.pl --srcdir $E --parser ../../pg/src/backend/parser/gram.y --output preproc.y) > out/ecpg.log 2>&1; echo "ecpg $?" >> out/status'
  fi
  for f in $(cd $W/d/cases && ls *.pl); do
    n=${f%.pl}
    echo "perl cases/$f < /dev/null > out/$n.out 2>&1; echo \"$n \$?\" >> out/status"
  done
} > $W/d/t.sh
# the host's answers, the same script in the same folder
cp -r $W/d $W/host
(cd $W/host && tail -n +2 t.sh > th.sh && env -u PERL5LIB -u PERLLIB -u PERL5OPT bash th.sh > /dev/null 2>&1)     # (t.sh less its cd /mnt/a)
cp -a $ST $W/d/perlroot
L=/mnt/a/perlroot/usr/lib/perl5/$V
mb=$(( $(du -sm $W/d | cut -f1) * 3 / 2 + 64 ))
mke2fs -q -t ext2 -b 1024 -N 65536 -d $W/d $W/disk.img ${mb}M
{
  echo 'mount hd0 /mnt/a'
  echo "PATH=/mnt/a/perlroot/usr/bin:/usr/busybox/mmu/bin:/usr/busybox/bin:/bin PERL5LIB=$L:$L/c4m32-c4ix ash /mnt/a/t.sh < /dev/null; echo \"T-EXIT \$?\""
  echo 'cd /'
  echo 'umount /mnt/a'
  echo 'exit'
} > $W/in.txt
t0=$(date +%s)
timeout 1800 ./c4pc-host --mmu -m 256 -d $IMAGES/disk --disk $W/disk.img $IMAGES/c4ix32.c4r < $W/in.txt 2>&1 | tr -d '\r' > $W/session.txt
secs=$(( $(date +%s) - t0 ))
rm -rf $W/got && mkdir -p $W/got
debugfs -R "rdump /out $W/got" $W/disk.img > /dev/null 2>&1
rm -f $W/disk.img
echo "  ---   perl: C4IX's perl $V against the host's $hv ($secs s)"
if [ ! -f $W/got/out/status ]; then echo "  FAIL  perl: the session left no results ($W/session.txt)"; exit 1; fi
cmp -s $W/host/out/status $W/got/out/status || { echo "  FAIL  perl: statuses (<: host, >: C4IX)"; diff $W/host/out/status $W/got/out/status | head -10; fail=1; }
nc=0; bad=0
for f in $(cd $W/host/out && find . -type f | sort); do
  [ $f = ./status ] && continue
  if cmp -s $W/host/out/$f $W/got/out/$f; then nc=$((nc + 1)); else bad=$((bad + 1)); echo "  FAIL  perl: ${f#./} differs"; diff $W/host/out/$f $W/got/out/$f 2>&1 | head -6; fi
done
[ $bad = 0 ] || fail=1
if [ $pg = 1 ]; then what="PostgreSQL's genbki.pl, Gen_fmgrtab.pl and ecpg's parse.pl ($(ls $W/host/out/genbki | wc -l) + $(ls $W/host/out/fmgr | wc -l) + $(ls $W/host/out/ecpg | wc -l) files) and"
else what="(no $PG: PostgreSQL's scripts left out)"; fi
[ $fail = 0 ] && echo "  ok    perl: $what $(ls $W/d/cases | wc -l) small programs: $nc outputs the host's, byte for byte"
[ $fail = 0 ] && rm -rf $W
exit $fail
