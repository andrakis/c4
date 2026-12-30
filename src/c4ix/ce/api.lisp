;; api.lisp -- ceapi, the code engine's JSON API (docs/codeengine.md), run
;; by c4sp: `c4sp api.lisp`. Installed as /var/ce/lib/api.lisp.
;;
;; It reads CE1 requests on its standard input, one a line, as httpd
;; passes them on:
;;     GET /api/funcs?image=3&q=main
;; and answers each on its standard output, "STATUS LENGTH" and a newline,
;; then LENGTH bytes of JSON. It ends at the end of its input.
;;
;; An endpoint /api/NAME is cedb's request NAME (upper case), its query's
;; parameters cedb's keys: /api/funcs?image=3&q=main asks cedb
;; "FUNCS image=3 q=main", and cedb's answer is passed on as it is. A
;; value's %-escapes go through as they are, and a + is a space (%20).
;; cedb is reached over TCP at CEDB (HOST:PORT; 127.0.0.1:7070 if it is
;; not set), on one connection kept from request to request and opened
;; again if it ends.
;;
;; What it answers itself:
;;   /api or /api/         200, the endpoints: {"api":1,"endpoints":[...]}
;;   another path          404
;;   a method not GET      405
;;   a parameter not k=v, its key not a-z, its value holding a space or a
;;                         control byte: 400
;;   cedb not answering    502
;; An error is {"error":"..."}, as cedb's are.
(begin
  ;; the endpoints, and cedb's request for each
  (define api:verbs (quote (("ping" "PING") ("builds" "BUILDS") ("images" "IMAGES") ("files" "FILES")
    ("funcs" "FUNCS") ("func" "FUNC") ("source" "SOURCE") ("line" "LINE") ("at" "AT")
    ("refs" "REFS") ("xref" "XREF") ("search" "SEARCH") ("stats" "STATS")
    ("match" "MATCH") ("cmp" "CMP") ("ops" "OPS"))))
  (define api:verb (lambda (name l)
    (if (empty? l) false
      (if (= (head (head l)) name) (index (head l) 1) (next api:verb name (tail l))))))
  (define api:names (lambda (l acc)
    (if (empty? l) acc
      (next api:names (tail l) (+ acc (if (= acc "") "" ",") (json:quote (head (head l))))))))
  (define api:index (+ "{\"api\":1,\"endpoints\":[" (api:names api:verbs "") "]}"))

  ;; where cedb is
  (define api:where (io:getenv "CEDB"))
  (if (not api:where) (set! api:where "127.0.0.1:7070"))
  (define api:hp (string:split ":" api:where))
  (define api:host (head api:hp))
  (define api:port (debug:parse (index api:hp 1)))

  ;; an answer, and an error
  (define api:send (lambda (status body) (io:write status " " (length body) "\n" body)))
  (define api:fail (lambda (status msg) (api:send status (+ "{\"error\":" (json:quote msg) "}"))))

  ;; the first position from i where s holds byte b, or -1
  (define api:find (lambda (s b i)
    (if (< (string:byte s i) 0) -1
      (if (= (string:byte s i) b) i (next api:find s b (+ i 1))))))

  ;; ---- cedb: one request on the kept connection, (STATUS BODY) or false ----
  (define api:fd false)
  (define api:exchange (lambda (line)
    (if (not api:fd) false
      (if (not (net:send api:fd line)) false
        (api:head (net:recv-line api:fd))))))
  (define api:head (lambda (h)
    (if (not h) false (api:head2 (string:split " " h)))))
  (define api:head2 (lambda (w)
    (if (!= (length w) 2) false (api:body (head w) (debug:parse (index w 1))))))
  (define api:body (lambda (status n)
    (if (= n 0) (list status "") (api:whole status n (net:recv api:fd n)))))
  (define api:whole (lambda (status n body)
    (if (not body) false (if (= (length body) n) (list status body) false))))
  (define api:drop (lambda ()
    (begin (if api:fd (net:close api:fd) false) (set! api:fd false) false)))
  ;; asked on the kept connection; if that fails, once more on a new one
  (define api:ask (lambda (line) (api:ask2 line (api:exchange line))))
  (define api:ask2 (lambda (line got)
    (if got got
      (begin (api:drop) (set! api:fd (net:connect api:host api:port)) (api:ask3 (api:exchange line))))))
  (define api:ask3 (lambda (got) (if got got (api:drop))))

  ;; ---- a query to cedb's keys: " k=v ...", or false (api:why says why) ----
  (define api:why "")
  (define api:bad (lambda (m) (begin (set! api:why m) false)))
  (define api:key (lambda (p i n)
    (if (>= i n) true
      (if (< (string:byte p i) 97) false
        (if (> (string:byte p i) 122) false (next api:key p (+ i 1) n))))))
  ;; v from position i, each + as %20; false if it holds a byte CE1 cannot carry
  (define api:value (lambda (v i from acc)
    (if (< (string:byte v i) 0) (+ acc (string:substr v from (- i from)))
      (if (= (string:byte v i) 43) (next api:value v (+ i 1) (+ i 1) (+ acc (string:substr v from (- i from)) "%20"))
        (if (<= (string:byte v i) 32) false
          (if (= (string:byte v i) 127) false (next api:value v (+ i 1) from acc)))))))
  (define api:params (lambda (parts acc)
    (if (empty? parts) acc
      (if (= (head parts) "") (next api:params (tail parts) acc)
        (api:param (head parts) (api:find (head parts) 61 0) (tail parts) acc)))))
  (define api:param (lambda (p eq rest acc)
    (if (< eq 1) (api:bad (+ "not key=value: " p))
      (if (not (api:key p 0 eq)) (api:bad (+ "not a parameter: " (string:substr p 0 eq)))
        (api:param2 (string:substr p 0 eq) (api:value (string:substr p (+ eq 1) (- (length p) (+ eq 1))) 0 0 "") rest acc)))))
  (define api:param2 (lambda (k v rest acc)
    (if (= v false) (api:bad (+ "a value " k "= cannot hold: a space or a control byte"))
      (api:params rest (+ acc " " k "=" v)))))

  ;; ---- a request ----
  (define api:handle (lambda (line) (api:request (string:split " " line))))
  (define api:request (lambda (w)
    (if (!= (length w) 2) (api:fail 400 "not a request: METHOD TARGET")
      (if (!= (head w) "GET") (api:fail 405 (+ "only GET is answered, not " (head w)))
        (api:target (index w 1) (api:find (index w 1) 63 0))))))
  (define api:target (lambda (t q)
    (if (< q 0) (api:route t "")
      (api:route (string:substr t 0 q) (string:substr t (+ q 1) (- (length t) (+ q 1)))))))
  (define api:route (lambda (path query)
    (if (if (= path "/api") true (= path "/api/")) (api:send 200 api:index)
      (if (if (< (length path) 6) true (!= (string:substr path 0 5) "/api/")) (api:fail 404 (+ "no such endpoint: " path))
        (api:call (api:verb (string:substr path 5 (- (length path) 5)) api:verbs) path query)))))
  (define api:call (lambda (verb path query)
    (if (not verb) (api:fail 404 (+ "no such endpoint: " path))
      (api:call2 verb (api:params (string:split "&" query) "")))))
  (define api:call2 (lambda (verb args)
    (if (= args false) (api:fail 400 api:why) (api:pass (api:ask (+ verb args "\n"))))))
  (define api:pass (lambda (got)
    (if (not got) (api:fail 502 (+ "cedb is not answering at " api:where))
      (api:send (head got) (index got 1)))))

  ;; ---- each line of standard input, to its end (a CR before the newline is dropped) ----
  (define api:chomp (lambda (l)
    (if (= (string:byte l (- (length l) 1)) 13) (string:substr l 0 (- (length l) 1)) l)))
  (define api:loop (lambda (line)
    (if (not line) (io:exit 0)
      (begin (api:handle (api:chomp line)) (next api:loop (io:read-line))))))
  (api:loop (io:read-line)))
