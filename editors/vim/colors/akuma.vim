" The colors of Akuma Tenshi. A terminal needs :set termguicolors
highlight clear
if exists('syntax_on') | syntax reset | endif
set background=dark
let g:colors_name = 'akuma'

function! s:set(names, text, background, style) abort
  for l:name in a:names
    execute 'highlight' l:name 'guifg=' . a:text 'guibg=' . a:background 'gui=' . a:style 'cterm=' . a:style
  endfor
endfunction

call s:set(['Normal'], '#e8dff0', '#1d1723', 'NONE')
call s:set(['NormalFloat', 'Pmenu', 'StatusLineNC', 'TabLine', 'TabLineFill'], '#e8dff0', '#2b2233', 'NONE')
call s:set(['StatusLine', 'PmenuSel', 'TabLineSel', 'Visual'], '#e8dff0', '#4a3a5c', 'NONE')
call s:set(['CursorLine', 'CursorColumn', 'ColorColumn'], 'NONE', '#2b2233', 'NONE')
call s:set(['LineNr', 'SignColumn', 'FoldColumn', 'Folded', 'NonText', 'SpecialKey'], '#a294b5', '#1d1723', 'NONE')
call s:set(['CursorLineNr'], '#ff5c7a', '#2b2233', 'bold')
call s:set(['VertSplit', 'WinSeparator'], '#4a3a5c', '#1d1723', 'NONE')
call s:set(['Cursor', 'MatchParen'], '#e8dff0', '#d6284b', 'NONE')
call s:set(['Search', 'IncSearch', 'CurSearch'], '#1d1723', '#f2c572', 'NONE')
call s:set(['Comment'], '#a294b5', 'NONE', 'italic')
call s:set(['Special', 'Error', 'ErrorMsg'], '#ff5c7a', 'NONE', 'bold')
call s:set(['Identifier', 'Directory'], '#8fb4ff', 'NONE', 'NONE')
call s:set(['String', 'MoreMsg', 'DiffAdd'], '#9fd89a', 'NONE', 'NONE')
call s:set(['Constant', 'Number', 'Boolean'], '#7fd6d0', 'NONE', 'NONE')
call s:set(['Type', 'StorageClass'], '#c9a0ff', 'NONE', 'NONE')
call s:set(['Title'], '#c9a0ff', 'NONE', 'bold')
call s:set(['Function', 'WarningMsg'], '#f2c572', 'NONE', 'NONE')
call s:set(['Statement', 'Operator', 'PreProc', 'Question', 'Todo'], '#ffa066', 'NONE', 'NONE')
call s:set(['Underlined'], '#7fd6d0', 'NONE', 'underline')
