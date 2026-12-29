;;; akuten-mode.el --- Major mode for .AKUTEN files  -*- lexical-binding: t; -*-

;;; Commentary:
;; Colors for Akuma Tenshi files, links to follow, inline images, and
;; `akuten-render', which shows values in place of the syntax.  The akuten
;; program does the reading.  The theme `akuma' has colors made for this mode,
;; but every other theme works as well.

;;; Code:

(require 'subr-x)
(require 'seq)

(defgroup akuten nil "AKUTEN documents." :group 'text)

(defcustom akuten-auto-show-images t
  "Show inline images when entering `akuten-mode' and after saving."
  :type 'boolean)

(defcustom akuten-program "akuten"
  "The program that reads AKUTEN files."
  :type 'string)

(defcustom akuten-confirm-functions t
  "Ask before running the functions of a file when rendering.
Functions run arbitrary commands from the file, so only set this to nil
for files you trust."
  :type 'boolean)

(defface akuten-code-face '((t :inherit font-lock-constant-face))
  "Face for fenced code blocks.")
(defface akuten-marker-face '((t :inherit font-lock-builtin-face :weight bold))
  "Face for the marks of the language, such as !:= and >:!.")
(defface akuten-name-face '((t :inherit font-lock-variable-name-face))
  "Face for the names of variables, lists, maps and blocks.")
(defface akuten-value-face '((t :inherit font-lock-string-face))
  "Face for values.")
(defface akuten-reference-face '((t :inherit font-lock-constant-face))
  "Face for references, such as $name.")
(defface akuten-kind-face '((t :inherit font-lock-type-face))
  "Face for kinds of blocks and languages of functions.")
(defface akuten-function-face '((t :inherit font-lock-function-name-face))
  "Face for the names of functions that are defined or called with !:( and !:>.")
(defface akuten-operator-face '((t :inherit font-lock-keyword-face))
  "Face for ->, in, and the operators of conditions.")
(defface akuten-heading-face '((t :inherit font-lock-function-name-face :weight bold))
  "Face for headings.")
(defface akuten-tag-face '((t :inherit font-lock-preprocessor-face))
  "Face for @tags.")
(defface akuten-done-face '((t :inherit font-lock-string-face))
  "Face for the box of done tasks.")
(defface akuten-task-face '((t :inherit font-lock-warning-face))
  "Face for the box of open tasks.")

(defconst akuten-image-regexp "!\\[\\([^]\n]*\\)\\](\\([^)\n]+\\))")
(defconst akuten-link-regexp "\\[\\([^]\n]+\\)\\](\\([^)\n]+\\))")
(defconst akuten-url-regexp "https?://[^] \t\n<>()\"]+")

(defconst akuten--name "[A-Za-z_][A-Za-z0-9_.-]*")

(defvar akuten-font-lock-keywords
  (let ((n akuten--name))
    `(("^```.*\n\\(?:.*\n\\)*?```$" 0 'akuten-code-face t)
      ("^[ \t]*;;.*$" 0 'font-lock-comment-face t)
      ("`[^`\n]+`" 0 'akuten-code-face)
      ;; Statements, each on lines of its own
      ("^[ \t]*\\(!:<\\)[ \t]*\\([^: \t\n]*\\)\\(?::\\([A-Za-z0-9_+.-]+\\)\\)?"
       (1 'akuten-marker-face) (2 'akuten-name-face) (3 'akuten-kind-face nil t))
      (,(concat "^[ \t]*\\(!:{\\)[ \t]*\\(" n "\\)?") (1 'akuten-marker-face) (2 'akuten-name-face nil t))
      (,(concat "^[ \t]*\\(!:(\\)[ \t]*\\(" n "\\)?") (1 'akuten-marker-face) (2 'akuten-function-face nil t)
       (,(concat "[(,][ \t]*\\(" n "\\)") nil nil (1 'akuten-name-face)))
      ("^[ \t]*\\(!:@\\)[ \t]*\\(.*?\\)[ \t]+\\(in\\)[ \t]+\\(.*\\)$"
       (1 'akuten-marker-face) (2 'akuten-name-face) (3 'akuten-operator-face) (4 'akuten-reference-face))
      ("^[ \t]*\\([!|]:\\?\\)" (1 'akuten-marker-face)
       ("\"\\(?:\\\\.\\|[^\"\\\n]\\)*\"" nil (goto-char (match-end 0)) (0 'akuten-value-face))
       ("==\\|!=\\|<=\\|>=\\|&&\\|||\\|[<>]\\|!\\(?:[^:]\\|$\\)" nil (goto-char (match-end 0)) (0 'akuten-operator-face)))
      ("^[ \t]*\\([>?@)}]:!\\)[ \t]*$" 1 'akuten-marker-face)
      ;; Calls
      (,(concat "\\(!:>\\)[ \t]*\\(" n "\\)\\(.*?\\)\\(<:!\\)")
       (1 'akuten-marker-face) (2 'akuten-function-face) (4 'akuten-marker-face)
       ("\"\\(?:\\\\.\\|[^\"\\\n]\\)*\"" (prog1 (match-end 3) (goto-char (match-beginning 3))) (goto-char (match-end 0))
        (0 'akuten-value-face)))
      ;; References come first, as they look like the beginning of a definition
      (,(concat "\\(!:=" n "=:!\\|!:\\$" n "\\$:!\\)") 1 'akuten-reference-face)
      (,(concat "\\(!:=\\)\\(" n "\\)\\(=\\)\\([^\n]*?\\)\\(=:!\\)")
       (1 'akuten-marker-face) (2 'akuten-name-face) (3 'akuten-marker-face)
       (4 'akuten-value-face keep) (5 'akuten-marker-face keep))
      (,(concat "\\(!:\\.\\)\\(" n "\\)\\(=\\)\\([^\n]*?\\)\\(\\.:!\\)")
       (1 'akuten-marker-face) (2 'akuten-name-face) (3 'akuten-marker-face)
       (4 'akuten-value-face keep) (5 'akuten-marker-face))
      ("\\$\\(?:{[A-Za-z0-9_]+}\\|[A-Za-z_][A-Za-z0-9_]*\\)" 0 'akuten-reference-face prepend)
      ("^[ \t]+.*?[ \t]\\(->\\)[ \t]" 1 'akuten-operator-face)
      ;; Documents
      ("^#\\{1,6\\} .*$" 0 'akuten-heading-face append)
      ("^[ ]*\\(- \\[[xX]\\]\\)" 1 'akuten-done-face)
      ("^[ ]*\\(- \\[ \\]\\)" 1 'akuten-task-face)
      ("^[ ]*\\(-\\) " 1 'akuten-operator-face)
      (,(concat "!?" akuten-link-regexp) 0 '(face link mouse-face highlight))
      (,akuten-url-regexp 0 '(face link mouse-face highlight))
      ("\\(?:^\\|[ \t(]\\)\\(@[[:alnum:]_-]+\\)" 1 'akuten-tag-face))))

(defun akuten--in-code-p (pos)
  "Non-nil if POS is inside a fenced code block."
  (save-excursion
    (goto-char pos)
    (let ((end (line-beginning-position)) (n 0))
      (goto-char (point-min))
      (while (re-search-forward "^```" end t) (setq n (1+ n)))
      (= 1 (% n 2)))))

(defun akuten--resolve (target)
  "Return local file for TARGET, or nil if it is a remote URL."
  (unless (string-match-p "\\`[a-z]+://\\|\\`mailto:" target)
    (expand-file-name (string-remove-prefix "file://" target)
                      (if buffer-file-name (file-name-directory buffer-file-name)
                        default-directory))))

(defun akuten--target-at-point ()
  "Return the link target on the current line at point, or nil."
  (let ((pt (point)) found)
    (save-excursion
      (dolist (re (list akuten-link-regexp akuten-url-regexp))
        (goto-char (line-beginning-position))
        (while (and (not found) (re-search-forward re (line-end-position) t))
          (when (and (<= (match-beginning 0) pt) (<= pt (match-end 0)))
            (setq found (if (eq re akuten-link-regexp) (match-string 2) (match-string 0)))))))
    found))

(defun akuten-open-link ()
  "Open the link at point: URLs in the browser, paths in Emacs."
  (interactive)
  (let ((target (akuten--target-at-point)))
    (cond ((null target) (user-error "No link at point"))
          ((akuten--resolve target) (find-file (akuten--resolve target)))
          (t (browse-url target)))))

(defun akuten-open-link-mouse (event)
  "Open the link under mouse EVENT."
  (interactive "e")
  (mouse-set-point event)
  (akuten-open-link))

(defvar-local akuten--image-overlays nil)

(defun akuten-hide-images ()
  "Remove inline images."
  (interactive)
  (mapc #'delete-overlay akuten--image-overlays)
  (setq akuten--image-overlays nil))

(defun akuten-show-images ()
  "Show local images from ![alt](path) under their lines."
  (interactive)
  (akuten-hide-images)
  (when (display-graphic-p)
    (let ((width (floor (* 0.8 (window-body-width (get-buffer-window) t)))))
      (save-excursion
        (goto-char (point-min))
        (while (re-search-forward akuten-image-regexp nil t)
          (let ((file (akuten--resolve (match-string 2)))
                (beg (match-beginning 0)) (end (match-end 0)))
            (when (and file (file-readable-p file) (not (akuten--in-code-p beg)))
              (let ((img (ignore-errors (create-image file nil nil :max-width width)))
                    (ov (make-overlay end end)))
                (when img
                  (overlay-put ov 'after-string
                               (concat "\n" (propertize " " 'display img)))
                  (push ov akuten--image-overlays))))))))))

(defun akuten-toggle-images ()
  "Show inline images, or hide them if shown."
  (interactive)
  (if akuten--image-overlays (akuten-hide-images) (akuten-show-images)))

;;; Values

(defvar-local akuten--render-overlays nil)

(defun akuten-unrender ()
  "Show the source again."
  (interactive)
  (mapc #'delete-overlay akuten--render-overlays)
  (setq akuten--render-overlays nil))

(defun akuten--spans (&rest options)
  "Ask the akuten program with OPTIONS what to show for this buffer."
  (unless (executable-find akuten-program)
    (user-error "The program %s is needed to render, see `akuten-program'" akuten-program))
  (let ((source (current-buffer)) (coding-system-for-read 'utf-8) (coding-system-for-write 'utf-8-unix)
        (default-directory (if buffer-file-name (file-name-directory buffer-file-name) default-directory)))
    (with-temp-buffer
      (let ((out (current-buffer)))
        (with-current-buffer source
          (save-restriction
            (widen)
            (apply #'call-process-region nil nil akuten-program nil (list out nil) nil "--spans" options))))
      (goto-char (point-min))
      (json-parse-buffer :object-type 'plist :false-object nil))))

(defun akuten-render ()
  "Show the document with its values in place of the syntax."
  (interactive)
  (akuten-unrender)
  (let ((answer (akuten--spans)))
    (when (and (plist-get answer :needs_run)
               (or (not akuten-confirm-functions)
                   (yes-or-no-p "Run the functions in this file? They can run any command. ")))
      (setq answer (akuten--spans "--run")))
    (seq-doseq (span (plist-get answer :spans))
      (let* ((text (plist-get span :text))
             (ov (make-overlay (1+ (plist-get span :start)) (1+ (plist-get span :end)))))
        (overlay-put ov 'display
                     (propertize text 'face (if (equal text "Error") 'error 'akuten-value-face)))
        (push ov akuten--render-overlays)))))

(defun akuten-toggle-render ()
  "Render variables and functions, or show the source if rendered."
  (interactive)
  (if akuten--render-overlays (akuten-unrender) (akuten-render)))

(defvar akuten-mode-map
  (let ((m (make-sparse-keymap)))
    (define-key m (kbd "C-c C-o") #'akuten-open-link)
    (define-key m (kbd "C-c C-i") #'akuten-toggle-images)
    (define-key m (kbd "C-c C-r") #'akuten-toggle-render)
    (define-key m [mouse-2] #'akuten-open-link-mouse)
    m))

;;;###autoload
(define-derived-mode akuten-mode text-mode "AKUTEN"
  "Major mode for editing .AKUTEN documents."
  (setq-local comment-start ";; ")
  (setq-local font-lock-multiline t)
  (setq-local font-lock-defaults '(akuten-font-lock-keywords))
  (when akuten-auto-show-images
    (add-hook 'after-save-hook #'akuten-show-images nil t)
    (when buffer-file-name (akuten-show-images))))

;;;###autoload
(add-to-list 'auto-mode-alist '("\\.[aA][kK][uU][tT][eE][nN]\\'" . akuten-mode))

(provide 'akuten-mode)
;;; akuten-mode.el ends here
