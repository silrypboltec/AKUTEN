if exists('b:did_ftplugin') | finish | endif
let b:did_ftplugin = 1
setlocal commentstring=;;\ %s comments=:;; expandtab shiftwidth=2 softtabstop=2
let b:undo_ftplugin = 'setlocal commentstring< comments< expandtab< shiftwidth< softtabstop<'

" Shows the document with its values in a new window. Functions do not run.
command! -buffer AkutenRender execute 'silent %yank z | new | setlocal buftype=nofile bufhidden=wipe | silent 0put z | silent %!akuten'
