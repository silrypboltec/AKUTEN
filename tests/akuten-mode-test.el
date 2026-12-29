;;; Run: emacs -Q --batch -L emacs -l tests/akuten-mode-test.el  -*- lexical-binding: t; -*-
(require 'akuten-mode)
(with-temp-buffer
  (insert "!:=x= 1 =:! !:=y=$x/${x}/$HOME=:!\n!:.l=x, text.:!\n!:.dot.ted=x.:!\n!:=l=:!\n!:=no=:!\n!:=me=$me=:!\n"
          "!:< f:sh\n  echo $((x + ${l[0]})) \"${l[1]}\"\n>:!\n!:=f=:!\n!:=v=$f=:!\n")
  (akuten-mode)
  (font-lock-ensure)
  (setq akuten-confirm-functions nil)
  (akuten-render)
  (let ((shown (mapcar (lambda (o) (substring-no-properties (overlay-get o 'display)))
                       (sort (copy-sequence akuten--render-overlays)
                             (lambda (a b) (< (overlay-start a) (overlay-start b))))))
        (want '("1" "1/1/$HOME" "" "" "1, text" "Error" "$me" "" "2 text" "2 text")))
    (unless (equal shown want) (error "Got %S, not %S" shown want)))
  (akuten-toggle-render)
  (when akuten--render-overlays (error "Still rendered")))
(message "akuten-mode: ok")
