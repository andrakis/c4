;; ce1-echo.lisp [PORT] -- a CE1 upstream for httpd's dispatch
;; (test-c4ix-apidispatch, docs/codeengine.md). It reads requests on its
;; standard input, as httpd's pipe children do, or with PORT from each
;; connection to that TCP port, one connection at a time. Each request
;; ("GET /PREFIX/NAME?k=v") is answered by NAME:
;;   die          not answered: the program ends
;;   sleep?ms=N   answered after N ms
;;   big?n=N      {"big":"xxx..."}, N x's
;;   text         "hello" and a newline, as text/plain
;;   anything     {"got":"THE REQUEST","n":K,"via":"pipe"|"tcp"}, K the
;;                requests this program has answered, this one counted
(begin
  (define n 0)
  (define conn false)
  (define via (if (empty? argv) "pipe" "tcp"))
  (define say (lambda (s) (if conn (net:send conn s) (io:write s))))
  (define send (lambda (status type body)
    (say (+ "" status " " (length body) (if type (+ " " type) "") "\n" body))))
  ;; NAME and its query's first value, from the request's last part
  (define last (lambda (l) (if (empty? (tail l)) (head l) (last (tail l)))))
  (define arg (lambda (q) (if (< (length q) 2) 0 (debug:parse (index (string:split "=" (index q 1)) 1)))))
  (define handle (lambda (line)
    (begin
      (set! n (+ n 1))
      (handle2 line (string:split "?" (last (string:split "/" line)))))))
  (define handle2 (lambda (line q)
    (if (= (head q) "die") (io:exit 3)
      (if (= (head q) "sleep") (begin (io:sleep (arg q)) (send 200 false (+ "{\"slept\":" (arg q) "}")))
        (if (= (head q) "big") (send 200 false (+ "{\"big\":\"" (string:repeat "x" (arg q)) "\"}"))
          (if (= (head q) "text") (send 200 "text/plain" "hello\n")
            (send 200 false (+ "{\"got\":" (json:quote line) ",\"n\":" n ",\"via\":\"" via "\"}"))))))))
  ;; standard input, to its end
  (define pipe (lambda (line)
    (if (not line) (io:exit 0) (begin (handle line) (next pipe (io:read-line))))))
  ;; a connection, to its end; then the next
  (define serve (lambda (line)
    (if (not line) (net:close conn) (begin (handle line) (next serve (net:recv-line conn))))))
  (define tcp (lambda (lfd)
    (begin (set! conn (net:accept lfd)) (if conn (serve (net:recv-line conn)) false) (next tcp lfd))))
  (if (empty? argv) (pipe (io:read-line))
    (tcp (net:listen (head argv)))))
