;; probe-ce.lisp PORT < probe-ce.in -- c4sp's string escapes and its io:,
;; net: and json: builtins (docs/codeengine.md, M1.3). test-ce-lisp runs it
;; with the native c4sp against tools/ce/fake-cedb.mjs, and test-ce-db with
;; /bin/c4sp in C4IX against cedb itself; both print probe-ce.txt, byte for
;; byte. C4SP_PROBE=yes is in the environment.
(begin
  (define show (lambda (name s) (print name (length s) (json:quote s))))
  ;; every escape the reader translates, and one it does not
  (show "newline" "a\nb")
  (show "tab" "a\tb")
  (show "return" "a\rb")
  (show "nul" "a\0b")
  (show "backslash" "a\\b")
  (show "quote" "a\"b")
  (show "hex" "\x41\x7a\x00\x1b")
  (show "not an escape" "a\qb")
  (show "c4lc's message" "#include needs \"file\" or <file>")
  (print "a byte past 127:" (string:byte "\xfe" 0))
  (print "json of a number:" (json:quote 42))
  ;; standard input: a line, three bytes, the rest, then its end
  (print "line:" (json:quote (io:read-line)))
  (print "three bytes:" (json:quote (io:read 3)))
  (print "the rest:" (json:quote (io:read-line)))
  (print "at the end:" (io:read-line) (io:read 5))
  ;; the environment
  (print "C4SP_PROBE:" (io:getenv "C4SP_PROBE"))
  (print "no such variable:" (io:getenv "C4SP_PROBE_NO_SUCH_VARIABLE"))
  ;; a CE1 conversation: PING, its head line, then its body by length
  (define fd (net:connect "127.0.0.1" (head argv)))
  (print "connected:" (not (= fd false)))
  (print "sent:" (net:send fd "PING\n"))
  (define line (net:recv-line fd))
  (print "head:" line)
  (print "body:" (net:recv fd (debug:parse (index (string:split " " line) 1))))
  (print "sent again:" (net:send fd "FOO\n"))
  (print "head again:" (net:recv-line fd))
  (print "closed:" (net:close fd))
  (io:write "io:write " 12 " bytes" "\n")
  (print "done"))
