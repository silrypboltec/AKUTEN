;;; akuma-theme.el --- The colors of Akuma Tenshi  -*- lexical-binding: t; -*-

;;; Code:

(deftheme akuma "Dark, with the colors of Akuma Tenshi.")

(let ((background "#1d1723") (surface "#2b2233") (border "#4a3a5c") (text "#e8dff0") (muted "#a294b5")
      (crimson "#d6284b") (red "#ff5c7a") (orange "#ffa066") (yellow "#f2c572") (green "#9fd89a")
      (cyan "#7fd6d0") (blue "#8fb4ff") (violet "#c9a0ff"))
  (custom-theme-set-faces
   'akuma
   `(default ((t :background ,background :foreground ,text)))
   `(cursor ((t :background ,red)))
   `(region ((t :background ,border :extend t)))
   `(highlight ((t :background ,border)))
   `(hl-line ((t :background ,surface :extend t)))
   `(fringe ((t :background ,background :foreground ,muted)))
   `(line-number ((t :inherit default :foreground ,muted)))
   `(line-number-current-line ((t :inherit default :foreground ,red)))
   `(vertical-border ((t :foreground ,border)))
   `(mode-line ((t :background ,border :foreground ,text)))
   `(mode-line-inactive ((t :background ,surface :foreground ,muted)))
   `(minibuffer-prompt ((t :foreground ,red :weight bold)))
   `(link ((t :foreground ,cyan :underline t)))
   `(shadow ((t :foreground ,muted)))
   `(isearch ((t :background ,yellow :foreground ,background)))
   `(lazy-highlight ((t :background ,border :foreground ,yellow)))
   `(show-paren-match ((t :background ,crimson :foreground ,text)))
   `(error ((t :foreground ,red :weight bold)))
   `(warning ((t :foreground ,orange)))
   `(success ((t :foreground ,green)))
   `(font-lock-builtin-face ((t :foreground ,red)))
   `(font-lock-comment-face ((t :foreground ,muted :slant italic)))
   `(font-lock-constant-face ((t :foreground ,cyan)))
   `(font-lock-function-name-face ((t :foreground ,yellow)))
   `(font-lock-keyword-face ((t :foreground ,orange)))
   `(font-lock-preprocessor-face ((t :foreground ,orange)))
   `(font-lock-string-face ((t :foreground ,green)))
   `(font-lock-type-face ((t :foreground ,violet)))
   `(font-lock-variable-name-face ((t :foreground ,blue)))
   `(font-lock-warning-face ((t :foreground ,orange)))
   `(akuten-heading-face ((t :foreground ,violet :weight bold)))
   `(akuten-code-face ((t :foreground ,muted)))))

;;;###autoload
(when load-file-name
  (add-to-list 'custom-theme-load-path (file-name-directory load-file-name)))

(provide-theme 'akuma)
;;; akuma-theme.el ends here
