" Akuma Tenshi (.AKUTEN)
if exists('b:current_syntax') | finish | endif
syntax case match

syntax include @akutenShell syntax/sh.vim
unlet! b:current_syntax
syntax include @akutenPython syntax/python.vim
unlet! b:current_syntax
syntax sync minlines=200

" Documents
syntax match akutenHeading /^#\{1,6} .*$/ contains=@akutenInline
syntax match akutenBullet /^\s*-\ze /
syntax match akutenTask /^\s*- \[ \]/
syntax match akutenDone /^\s*- \[[xX]\]/
syntax match akutenTag /\%(^\|[ \t(]\)\zs@[[:alnum:]_-]\+/
syntax match akutenLink /!\?\[[^]]*\]([^)]*)/
syntax match akutenLink "https\?://[^] \t<>()\"]\+"
syntax match akutenCode /`[^`]\+`/
syntax region akutenFence start=/^```/ end=/^```/ keepend

" Values
syntax match akutenReference /\$\%({\w\+}\|\w\+\)/ contained
syntax match akutenStrict /!:=\h[[:alnum:]_.-]*=:!/
syntax match akutenStrict /!:\$\h[[:alnum:]_.-]*\$:!/
syntax region akutenVariable matchgroup=akutenMark start=/!:=\ze\h[[:alnum:]_.-]*=\%(:!\)\@!/ end=/=:!/ oneline keepend contains=akutenName
syntax region akutenList matchgroup=akutenMark start=/!:\.\ze\h[[:alnum:]_.-]*=/ end=/\.:!/ oneline keepend contains=akutenName
syntax match akutenName /\%(!:[=.]\)\@3<=\h[[:alnum:]_.-]*/ contained nextgroup=akutenEquals
syntax match akutenEquals /=/ contained nextgroup=akutenValue
syntax match akutenValue /.\+/ contained contains=akutenReference,akutenStrict,akutenCall
syntax region akutenString start=/"/ skip=/\\./ end=/"/ oneline contained contains=akutenReference,akutenStrict
syntax match akutenOperator /[=!<>]=\|&&\|||\|[<>]\|!:\@!/ contained
syntax match akutenIn /\<in\>/ contained nextgroup=akutenSource skipwhite
syntax match akutenSource /\S.*$/ contained

" Statements
syntax region akutenCall matchgroup=akutenMark start=/!:>/ end=/<:!/ oneline contains=akutenFunction,akutenString,akutenReference,akutenStrict
syntax match akutenFunction /\h[[:alnum:]_.-]*\ze\s*(/ contained
syntax match akutenStatement /^\s*!:?.*$/ contains=akutenMark,akutenString,akutenReference,akutenStrict,akutenOperator
syntax match akutenStatement /^\s*|:?.*$/ contains=akutenMark,akutenString,akutenReference,akutenStrict,akutenOperator
syntax match akutenStatement /^\s*!:@.*$/ contains=akutenMark,akutenIn,akutenLocal
syntax match akutenStatement /^\s*!:(.*$/ contains=akutenMark,akutenFunction,akutenLocal
syntax match akutenStatement /^\s*!:{.*$/ contains=akutenMark,akutenLocal
syntax match akutenLocal /\<\h[[:alnum:]_.-]*\>\ze\s*\%([,)=]\|in\>\|$\)/ contained
syntax match akutenMark /[!|]:?\|!:[@({<]\|^\s*[>?@)}]:!\s*$/ contained
syntax match akutenEnd /^\s*[?@)}]:!\s*$/
syntax match akutenArrow /->/ contained
syntax match akutenEntry /^\s\+.\{-1,}\s->\s.*$/ contains=akutenArrow,akutenReference,akutenStrict,akutenCall

" Blocks
syntax match akutenHeader /^\s*!:<.*$/ contained contains=akutenMark,akutenKind,akutenBlockName
syntax match akutenBlockName /\%(!:<\s*\)\@<=\h[[:alnum:]_.-]*/ contained
syntax match akutenKind /:\zs[[:alnum:]_+.-]\+\ze\s*$/ contained
syntax region akutenBlock matchgroup=NONE start=/^\ze\s*!:</ matchgroup=akutenMark end=/^\s*>:!\s*$/ keepend contains=akutenHeader,akutenComment,akutenEntry,akutenStatement,akutenEnd,akutenCall,akutenReference,akutenStrict
syntax region akutenBlock matchgroup=NONE start=/^\ze\s*!:<\s*\h[[:alnum:]_.-]*:\%(sh\|bash\)\s*$/ matchgroup=akutenMark end=/^\s*>:!\s*$/ keepend contains=akutenHeader,@akutenShell
syntax region akutenBlock matchgroup=NONE start=/^\ze\s*!:<\s*\h[[:alnum:]_.-]*:\%(python\|py\)\s*$/ matchgroup=akutenMark end=/^\s*>:!\s*$/ keepend contains=akutenHeader,@akutenPython

syntax match akutenComment /^\s*;;.*$/
syntax cluster akutenInline contains=akutenVariable,akutenList,akutenStrict,akutenCall,akutenTag,akutenLink,akutenCode

highlight default link akutenMark Special
highlight default link akutenEnd Special
highlight default link akutenName Identifier
highlight default link akutenLocal Identifier
highlight default link akutenBlockName Identifier
highlight default link akutenEquals Special
highlight default link akutenValue String
highlight default link akutenString String
highlight default link akutenReference Constant
highlight default link akutenStrict Constant
highlight default link akutenSource Constant
highlight default link akutenKind Type
highlight default link akutenFunction Function
highlight default link akutenOperator Operator
highlight default link akutenIn Operator
highlight default link akutenArrow Operator
highlight default link akutenBullet Operator
highlight default link akutenComment Comment
highlight default link akutenHeading Title
highlight default link akutenCode Comment
highlight default link akutenFence Comment
highlight default link akutenTag PreProc
highlight default link akutenLink Underlined
highlight default link akutenTask Todo
highlight default link akutenDone String

let b:current_syntax = 'akuten'
