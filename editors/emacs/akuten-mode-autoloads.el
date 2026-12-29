;;; akuten-mode-autoloads.el --- autoloads for akuten-mode  -*- lexical-binding: t; -*-
(autoload 'akuten-mode "akuten-mode" "Major mode for editing .AKUTEN documents." t)
(add-to-list 'auto-mode-alist '("\\.[aA][kK][uU][tT][eE][nN]\\'" . akuten-mode))
(when load-file-name
  (add-to-list 'custom-theme-load-path (file-name-directory load-file-name)))
;;; akuten-mode-autoloads.el ends here
