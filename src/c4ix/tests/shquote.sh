# shquote.sh: the C4IX shell's quoting and expansion, run by c4ix-sh in
# make test-c4ix-sh, its output held against shquote.txt. args prints each
# argument it is given in brackets: [] is an empty one.
echo shquote: begin
echo '== single quotes: all as written'
args 'a b' 'c  d' '$HOME' 'x\y' '"q"' '#' '|;&<>*?' 'it''s'
echo '== double quotes: $ expands, and \ escapes only $ " \ ` and a newline'
X=val
args "a  b" "$X" "${X}" "pre$X.post" "\$X" "\"" "\\" "\a" "\`" "it's" "$?" "a'b" "a|b;c&d>e<f#g"
echo '== empty arguments'
args "" '' a"" "" b
args ""
echo '== an unset variable: no word bare, an empty word quoted'
args $NOPE "$NOPE" x$NOPE ${NOPE}
echo '== backslash outside quotes'
args a\ b \'x\' \"y\" \\ \$X \# \; \a
echo '== quotes join what touches them'
args a"b c"d 'e'"f"g h'i j' "$X"'$X'$X
echo '== quoted operators are text'
args 'a|b' "c;d" e\&f 'g>h' "<" '#no' x#y "*" '?'
args one # a comment
args one;# a comment after ;
echo '== one command after another'
args one; args two;args three
echo '== the last status'
sh -c 'exit 3'; args $? "$?" ${?} x$?y
sh -c 'exit 4'
args $?
echo '== a variable inside a word'
args ${X}y $X.z $Xy "${X}y" pre$X/post ~$X
echo '== a dollar with no name'
args $ a$ '$' "$" $/ "a $ b"
echo '== unquoted values split at blanks'
Y='a  b   c'
Z=' lead trail '
args $Y "$Y" x$Y $Z "$Z"
A="one two" B=three
args $A $B "$A$B"
echo '== backslash-newline continues a line'
args one \
two
args "a\
b" 'c\
d' e\
f
echo '== a quote open across lines'
args "multi
line" 'single
quoted' end
echo '== wildcards: bare ones, and those of an unquoted value (POSIX)'
mkdir /tmp/gl
echo x > /tmp/gl/a.c
echo x > /tmp/gl/b.c
echo x > /tmp/gl/c.h
cd /tmp/gl
args *.c "*.c" '*'.c \*.c ?.h "?".h
G='*.c'
args $G "$G"
cd /
args /tmp/gl/*.c "/tmp/gl"/*.h
echo '== redirection to a quoted name'
echo hi there > '/tmp/a b'
cat "/tmp/a b"
args one two < "/tmp/a b"
F='/tmp/a b'
cat < "$F"
echo '== -c: its arguments are $0 $1 ...'
sh -c 'args "$0" "$1" "$2" $# $1' zero "a b" ""
sh -c 'args "a  b" c'
sh -c "args 'ssh-ed25519 AAAAC3Nza  key comment'"
sh -c 'echo "a  b" c'
echo '== the arguments of a script'
echo 'args "$0" "$1" "$2" $#' > /tmp/pos.sh
sh /tmp/pos.sh 'a b' ''
echo '== an open quote in -c is an error'
sh -c 'args "a'; args status $?
echo '== a bad substitution runs nothing, and ends a script (2)'
sh -c 'args ${X'
args status $?
sh -c 'args ${A B}'; args status $?
echo '== a prompt waits for the quote to close'
echo 'args "one
two" three' > /tmp/in
# -i: a file of commands is no terminal, and gets no prompt without it
sh -i < /tmp/in
echo '== the input ending inside a quote runs nothing'
echo 'args before
args "never' > /tmp/open.sh
sh /tmp/open.sh; args status $?
echo '== PATH'
P=/bin
PATH="$P:/usr/bin:/usr/games/bin"
args "$PATH"
echo shquote: end
