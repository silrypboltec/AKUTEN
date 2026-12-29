;;; Run: emacs -Q --batch -L editors/emacs -l tests/akuten-mode-test.el  -*- lexical-binding: t; -*-
(require 'akuten-mode)
(load "akuten-mode-autoloads" nil t)
(setq akuten-program (expand-file-name "build/akuten"))

(defun check (what got want)
  (unless (equal got want) (error "%s: got %S, not %S" what got want)))

(with-temp-buffer
  (insert "é !:=x= 1 =:! !:=no=:!\n!:.l=x, text.:!\n!:@ i in l\n- !:$i$:!\n@:!\n!:< f:sh\n  echo $((x + 1))\n>:!\n!:=f=:!\n")
  (akuten-mode)
  (setq akuten-confirm-functions nil)
  (akuten-render)
  (check "render"
         (mapcar (lambda (o) (substring-no-properties (overlay-get o 'display))) (reverse akuten--render-overlays))
         '("1" "Error" "" "- 1\n- text\n" "" "2"))
  (check "place" (overlay-start (car (last akuten--render-overlays))) 3)
  (akuten-toggle-render)
  (check "source" akuten--render-overlays nil))

(with-temp-buffer
  (insert ";; note\n# Title\n!:=name=a $ref b=:! !:=ref=:!\n!:< apps:keys\n  a -> b\n>:!\n!:( launch(app)\n):!\n"
          "!:> launch(\"x\") <:!\n!:@ i in l\n!:$i$:!\n@:!\n!:? $a == \"b\"\n?:!\n!:{ theme =\n}:!\n- [x] done @tag\n")
  (akuten-mode)
  (font-lock-ensure)
  (dolist (want '((";; note" font-lock-comment-face) ("Title" akuten-heading-face)
                  ("!:=name" akuten-marker-face) ("name=" akuten-name-face) ("a $ref" akuten-value-face)
                  ("$ref" akuten-reference-face) (" b=:!" akuten-value-face) ("=:! " akuten-marker-face)
                  ("!:=ref" akuten-reference-face) ("apps" akuten-name-face) ("keys" akuten-kind-face)
                  ("-> b" akuten-operator-face) (">:!" akuten-marker-face) ("launch(app" akuten-function-face)
                  ("app)" akuten-name-face) ("launch(\"" akuten-function-face) ("\"x\"" akuten-value-face)
                  ("<:!" akuten-marker-face) ("in l" akuten-operator-face) ("!:$i" akuten-reference-face)
                  ("== " akuten-operator-face) ("\"b\"" akuten-value-face) ("theme" akuten-name-face)
                  ("}:!" akuten-marker-face) ("- [x]" akuten-done-face) ("@tag" akuten-tag-face)))
    (goto-char (point-min))
    (search-forward (car want))
    (let ((face (get-text-property (match-beginning 0) 'face)))
      (check (car want) (if (consp face) (car face) face) (cadr want)))))

(load-theme 'akuma t)
(check "theme" (face-foreground 'akuten-marker-face nil t) "#ff5c7a")
(message "akuten-mode: ok")
