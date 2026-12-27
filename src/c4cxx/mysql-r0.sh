#!/bin/bash
# mysql-r0.sh build DIR TARBALL | mtr DIR [SUITE] | quick DIR
# R0, the reference for c4cxx's MySQL work (src/c4cxx/README.md, "MySQL
# 5.1"): MySQL 5.1.73 built natively by gcc -m32 and g++ -m32
# -fno-exceptions -fno-rtti, through MySQL's own configure and Makefiles,
# with the engines C4IX's configure chose (MyISAM, MEMORY, CSV; MERGE is
# always in) and no C++ library: MySQL's own operator new and delete
# (mysql_cv_use_mysys_new, as C4IX's configure decided), an empty libstdc++
# so that any other need of it is an undefined symbol, placement new from
# src/c4cxx/mysql/cxxinc. A host without 32-bit curses gets a termcap stub
# for libedit (src/c4cxx/mysql/termcap-stub.c).
#
#   build DIR TARBALL  unpack TARBALL into DIR/src (once), configure, make
#   mtr DIR [SUITE]    mysql-test-run on it (default suite main), with the
#                      fixes 2013's harness needs on a current Perl; one line
#                      a test, "name result ms", in DIR/mtr-SUITE.txt
#   quick DIR          the tests in src/c4cxx/mysql/quick.txt only
#                      (DIR/mtr-quick.txt)
#
# From the c4 tree's root. Logs in DIR/logs. MTR_BUILD_THREAD picks the
# ports (default 377: 13770 and up). Uses up to ARGUS_CORES (or 6) jobs.
set -u
C=$(pwd)
M=$C/src/c4cxx/mysql
cmd=${1:-}; R=${2:-}
[ -n "$R" ] || { echo "usage: mysql-r0.sh build DIR TARBALL | mtr DIR [SUITE] | quick DIR"; exit 2; }
mkdir -p $R/logs
N=${ARGUS_CORES:-6}
case $cmd in
build)
	TB=${3:-}
	if [ ! -d $R/src ]; then
		[ -f "$TB" ] || { echo "mysql-r0.sh: no tarball '$TB'"; exit 2; }
		tar xzf $TB -C $R && mv $R/mysql-5.1.73 $R/src || exit 1
	fi
	mkdir -p $R/stub/lib
	gcc -m32 -O1 -c $M/termcap-stub.c -o $R/stub/termcap.o && ar rc $R/stub/lib/libtermcap.a $R/stub/termcap.o || exit 1
	rm -f $R/stub/lib/libstdc++.a; ar rc $R/stub/lib/libstdc++.a
	cd $R/src || exit 1
	if [ ! -f config.status ] || [ -n "${RECONF:-}" ]; then
		mysql_cv_use_mysys_new=yes CC="gcc -m32" CXX="g++ -m32" \
		CFLAGS="-O1 -std=gnu89 -fpermissive -w -fno-strict-aliasing -fwrapv" \
		CXXFLAGS="-O1 -std=gnu++98 -fpermissive -w -fno-strict-aliasing -fwrapv -fno-exceptions -fno-rtti -nostdinc++ -isystem $M/cxxinc" \
		LDFLAGS="-m32 -L$R/stub/lib" \
		./configure --build=i686-pc-linux-gnu --prefix=$R/inst \
			--without-docs --without-man --without-debug --disable-shared --without-ssl \
			--with-zlib-dir=bundled --with-plugins=myisam,heap,csv --with-libedit \
			> $R/logs/configure.log 2>&1 || { echo "mysql-r0.sh: configure failed ($R/logs/configure.log)"; exit 1; }
	fi
	[ $N -gt 8 ] && N=8
	make -j$N > $R/logs/make.log 2>&1 || { echo "mysql-r0.sh: make failed ($R/logs/make.log)"; grep -a -m5 ' Error \|undefined reference' $R/logs/make.log; exit 1; }
	ls -la sql/mysqld client/mysqltest client/mysql
	size sql/mysqld
	;;
mtr|quick)
	if [ $cmd = quick ]; then SUITE=quick; tests=$(grep -v '^#' $M/quick.txt); else SUITE=${3:-main}; tests=; fi
	[ $N -gt 6 ] && N=6
	cd $R/src/mysql-test || exit 1
	# 2013's mysql-test-run on a current Perl: "." left @INC in 5.26
	# (PERL_USE_UNSAFE_INC), and 5.22 refuses defined(@array), defined
	# @$ref and defined(%hash): on a reference that meant "set", on an array
	# or hash "not empty" (an idempotent edit of the copy in DIR)
	find . -name '*.pl' -o -name '*.pm' | xargs sed -i -E \
		-e 's/defined[ ]*\([ ]*[@%]\$([A-Za-z_][A-Za-z_0-9:]*)[ ]*\)/defined(\$\1)/g' \
		-e 's/defined[ ]+[@%]\$([A-Za-z_][A-Za-z_0-9:]*)/defined \$\1/g' \
		-e 's/defined[ ]*\([ ]*([@%][A-Za-z_][A-Za-z_0-9:]*)[ ]*\)/\1/g' \
		-e 's/defined[ ]+([@%][A-Za-z_][A-Za-z_0-9:]*)/\1/g'
	L=$R/logs/mtr-$SUITE.log
	s=$(date +%s)
	if [ $SUITE = quick ]; then set -- $tests; else set -- --suite=$SUITE; fi
	PERL_USE_UNSAFE_INC=1 perl mysql-test-run.pl --force --parallel=$N \
		--mtr-build-thread=${MTR_BUILD_THREAD:-377} --vardir=$R/var-$SUITE \
		--testcase-timeout=15 --max-test-fail=0 --skip-ndb "$@" < /dev/null > $L 2>&1
	e=$?
	grep -a -E '^\S+\.\S+ .*\[ (pass|fail|skipped|disabled) \]' $L \
		| sed -E 's/^(\S+) .*\[ (\S+) \] *([0-9]*).*/\1 \2 \3/' | sort > $R/mtr-$SUITE.txt
	echo "mysql-r0.sh $cmd: exit $e after $(( $(date +%s) - s )) s:" \
		$(for k in pass fail skipped disabled; do echo "$k $(grep -c " $k" $R/mtr-$SUITE.txt)"; done)
	grep -a -E '^Failing test' $L
	exit $e
	;;
*) echo "usage: mysql-r0.sh build DIR TARBALL | mtr DIR [SUITE] | quick DIR"; exit 2 ;;
esac
