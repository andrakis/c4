#!/bin/bash
# mysql-units.sh [-gxx | -parse | -translate | -compile] [-c4ix] [UNIT...]
# MySQL 5.1.73's C++ units (src/c4cxx/README.md, "MySQL 5.1"), one at a
# time, as blood-units.sh does Blood's. From the c4 tree's root (c4cxx built
# there, or C4CXX). MYSQL_DIR is MySQL 5.1.73's unpacked source, which needs
# no configure: config.h is C4IX's, made by MySQL's configure inside C4IX
# (src/c4cxx/mysql/config.h), and mysql_version.h is the same run's.
# sql/lex_hash.h, which gen_lex_hash makes when MySQL builds, comes from
# MYSQL_GEN (default MYSQL_DIR/sql): a native build of MySQL makes it.
#
#   -gxx        g++ -m32 -std=gnu++98 -fno-exceptions -fno-rtti, glibc's
#               headers and no C++ library (-nostdinc++, mysql/cxxinc/new):
#               the oracle; every unit must pass
#   -parse      c4cxx -parse (the default)
#   -translate  c4cxx to C
#   -compile    c4cxx to C, then gcc -m32 and c4lc (C4CXX_LC, default
#               ./c4sc-host32) compile what it wrote; c4lc with -fno-builtin,
#               as C4IX's programs are (malloc and free are libc's functions)
#   -c4ix       c4cxx reads C4IX's libc headers (as -isystem), not glibc's
#
# Prints each unit that fails with its first error, and a count; exit 0 only
# if every unit passes. W keeps the outputs (default a scratch directory);
# C4CXX_FLAGS goes to c4cxx (X6: -flinkonce).
R=$(pwd)
M=$R/src/c4cxx/mysql
S=${MYSQL_DIR:-}
GEN=${MYSQL_GEN:-$S/sql}
LC=${C4CXX_LC:-./c4sc-host32}
CXX=${C4CXX:-./c4cxx}
if [ -z "$S" ] || [ ! -f $S/sql/mysqld.cc ]; then echo "mysql-units.sh: MYSQL_DIR must be MySQL 5.1.73's source (now '$S')"; exit 2; fi
if [ -z "$W" ]; then
	W=$(mktemp -d)
	trap 'rm -rf $W' EXIT
fi
mode=-parse sys=glibc
while [ $# -gt 0 ]; do
	case $1 in
	-gxx|-parse|-translate|-compile) mode=$1 ;;
	-c4ix) sys=c4ix ;;
	-*) echo "mysql-units.sh: unknown option $1"; exit 2 ;;
	*) break ;;
	esac
	shift
done
units=${*:-$(cat $M/units.txt)}
# the files MySQL's configure and gen_lex_hash make, first on the path
G=$W/gen
mkdir -p $G
cp $M/config.h $G/config.h; cp $M/config.h $G/my_config.h; cp $M/mysql_version.h $G/
if [ -f $GEN/lex_hash.h ]; then cp $GEN/lex_hash.h $G/; fi
GCC_INC=$(gcc -m32 -print-file-name=include)
GLIBC="-I /usr/include/$(gcc -print-multiarch) -I /usr/include -I $GCC_INC"
GNU="-D __GNUC__=$(gcc -dumpversion | cut -d. -f1) -D __GNUC_MINOR__=0 -D __GNUC_PATCHLEVEL__=0 -D __i386__=1 -D __linux__=1"
C4IX="-isystem $R/src/c4ix/libc/include -isystem $R/src/c4ix/include"
n=0 bad=0
: > $W/fails.txt
for u in $units; do
	d=$(dirname $u) b=$(echo ${u%.cc} | tr / _)
	I="-I $G -I $M/shim -I $S/include -I $S/$d -I $S -I $S/sql -I $S/regex -I $S/storage/myisam -I $S/storage/heap -I $S/zlib"
	D="-D DBUG_OFF -D HAVE_CONFIG_H -D _GNU_SOURCE"
	D="$D -D DEFAULT_MYSQL_HOME=\"/usr/local\" -D MYSQL_DATADIR=\"/var/mysql\" -D SHAREDIR=\"/usr/local/share/mysql\" -D PLUGINDIR=\"/usr/local/lib/mysql/plugin\""
	case $u in sql/*|storage/*/ha_*) D="$D -D MYSQL_SERVER" ;; esac
	# mysqlbinlog.cc includes strings/decimal.c; mysql.cc libedit's readline.h
	case $u in client/mysqlbinlog.cc) I="$I -I $S/strings" ;; client/mysql.cc) I="$I -I $S/cmd-line-utils/libedit" ;; esac
	n=$((n + 1))
	case $mode in
	-gxx)
		sys=glibc
		# glibc's sigwait is POSIX's, which C4IX's config.h does not say
		if ! (cd $S && g++ -m32 -std=gnu++98 -fno-exceptions -fno-rtti -fpermissive -w -nostdinc++ \
				-isystem $M/cxxinc $I $D -D HAVE_SIGWAIT=1 -c -o $W/$b.o $u) > $W/$b.err 2>&1; then
			bad=$((bad + 1))
			echo "$u: g++: $(grep -m1 error $W/$b.err | cut -c1-200)" | tee -a $W/fails.txt
		fi
		continue ;;
	esac
	if [ $sys = glibc ]; then H="$GLIBC $GNU -D HAVE_SIGWAIT=1"; else H="$C4IX -D __C4IX_UNSIGNED_SIZE_T"; fi
	if [ $mode = -parse ]; then o=-parse; else o="-o $W/$b.c"; fi
	if ! (cd $S && $R/$CXX -x c++ $C4CXX_FLAGS $o -I $M/cxxinc $I $D $H $u) > $W/$b.err 2>&1; then
		bad=$((bad + 1))
		echo "$u: $(grep -m1 -i error $W/$b.err | cut -c1-200)" | tee -a $W/fails.txt
	elif [ $mode = -compile ] && ! gcc -m32 -std=gnu99 -fpermissive -w -c -o $W/$b.o $W/$b.c > $W/$b.gcc 2>&1; then
		bad=$((bad + 1))
		echo "$u: gcc: $(grep -m1 error $W/$b.gcc | cut -c1-200)" | tee -a $W/fails.txt
	elif [ $mode = -compile ] && [ $sys = c4ix ] && ! $LC compile -P -fno-builtin -c $W/$b.c $W/$b.c4o > $W/$b.lc 2>&1; then
		bad=$((bad + 1))
		echo "$u: c4lc: $(grep -v '^;;' $W/$b.lc | grep -v '^warning' | head -1 | cut -c1-200)" | tee -a $W/fails.txt
	fi
done
echo "mysql-units.sh $mode ($sys headers): $((n - bad)) of $n units pass"
[ $bad = 0 ]
