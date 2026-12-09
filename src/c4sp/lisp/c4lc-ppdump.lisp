;; Dump a preprocessed token stream, for differential testing against
;; gcc -E: the two must agree token for token, which is a stronger
;; check than comparing text (whitespace and line markers differ).
(begin
	;; c4r.lisp for cons, which c4lc-pp.lisp uses in the #elif branch and
	;; which reaches it via c4lc.lisp in the real pipeline
	(load "c4r.lisp")
	(load "c4lc-lex.lisp")
	(load "c4lc-pp.lisp")
	(define Args argv)
	(define paths nil)
	;; -I DIR, -D NAME[=VALUE] and -U NAME, spaced or joined (-IDIR, -DNAME,
	;; -UNAME) as cc users write them; -U is "!NAME" (pp:predefine)
	(define joined? (lambda (a p) (if (> (length a) 2) (= (string:substr a 0 2) p) false)))
	(define rest (lambda (a) (string:substr a 2 (- (length a) 2))))
	(define flags (lambda ()
		(if (empty? Args) nil
		(if (= (+ "" (head Args)) "-I")
			(begin
				(set! paths (+ paths (list (+ "" (index Args 1)))))
				(set! Args (tail (tail Args)))
				(next flags))
		(if (= (+ "" (head Args)) "-D")
			(begin
				(pp:predefine (+ "" (index Args 1)))
				(set! Args (tail (tail Args)))
				(next flags))
		(if (= (+ "" (head Args)) "-U")
			(begin
				(pp:predefine (+ "!" (index Args 1)))
				(set! Args (tail (tail Args)))
				(next flags))
		(if (joined? (+ "" (head Args)) "-I")
			(begin
				(set! paths (+ paths (list (rest (+ "" (head Args))))))
				(set! Args (tail Args))
				(next flags))
		(if (joined? (+ "" (head Args)) "-D")
			(begin
				(pp:predefine (rest (+ "" (head Args))))
				(set! Args (tail Args))
				(next flags))
		(if (joined? (+ "" (head Args)) "-U")
			(begin
				(pp:predefine (+ "!" (rest (+ "" (head Args)))))
				(set! Args (tail Args))
				(next flags))
		nil)))))))))
	(flags)
	(set! pp:paths paths)
	(define dump (lambda (l)
		(if (empty? l) nil
		(begin
			(define t (head l))
			(print (+ "" (head t)) (+ "" (head (tail t))))
			(next dump (tail l))))))
	(dump (pp:file (head Args))))
