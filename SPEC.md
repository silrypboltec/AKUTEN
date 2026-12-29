# The Akuma Tenshi Language

Version 2. Everything from version 1 means the same as before. Files are UTF-8 text with any name that ends in `.AKUTEN`; upper and lower case of the ending do not matter.

An AKUTEN file is a document that people read, with definitions in it that programs read. A program decides what the definitions mean. This text describes what is the same everywhere.

- [Documents](#documents): headings, tasks, links
- [Definitions](#definitions): variables, lists, blocks, functions
- [Values](#values): what references become
- [Statements](#statements): conditions, loops, maps and functions of the language itself
- [Schemas](#schemas): what a program accepts
- [JSON](#json): how other languages read AKUTEN
- [Nix packages](#nix-packages)
- [Fish](#fish)
- [Writing another reader](#writing-another-reader)

## Documents

The first line may be `;; AKUTEN 2`, or `;; AKUTEN 1` in files without [statements](#statements). It lets tools detect the type without the file name.

| You write                               | It is                                            |
|-----------------------------------------|--------------------------------------------------|
| `;; text`                               | a comment, if it is all of the line              |
| `# text`                                | a heading, up to `######`                        |
| `- text`                                | a list item, two spaces of indentation per level |
| `- [ ] text`, `- [x] text`              | an open task, a done task                        |
| `@word`                                 | a tag: letters, digits, `-` and `_`              |
| `[text](target)`, `https://...`         | a link to a URL or a file                        |
| `![alt](target)`                        | an image                                         |
| three backticks, lines, three backticks | code                                             |
| anything else                           | text                                             |

These are for people and editors. They have no meaning for programs, except that nothing is read as a definition in comments, in code and in `` `backticks` ``. The backticks of code start at the beginning of the line.

## Definitions

| You write               | It is                                            |
|-------------------------|--------------------------------------------------|
| `!:=name=value=:!`      | a variable                                       |
| `!:.name=item, item.:!` | a list                                           |
| `!:< name:kind` … `>:!` | a block, or a function if its kind is a language |
| `!:=name=:!`            | a reference to any variable, list or function    |
| `$name`, `${name}`      | the same, inside of values                       |
| `!:{ name =` … `}:!`    | a [map](#maps)                                   |
| `!:$name$:!`            | a reference as well, also inside of `!:=…=:!`    |

**Names** consist of letters, digits, `_`, `-` and `.`, and start with a letter or `_`. By convention, a name with a dot belongs to the program (`border.width`), and one without a dot is a variable that the author made up.

**Variables and lists** stand anywhere in a line, also several of them, and end on that line. Spaces around the value do not count. The value ends at the first `=:!` or `.:!`.

**Blocks** start with a line `!:< name:kind`, and end with a line that has only `>:!`:

```
!:< apps:keys
  ;; a comment
  Super + b -> run firefox
>:!
```

The program knows some kinds of blocks and decides what their lines mean. `keys` also stands for `keys.resize` or any other `keys.NAME`. There are three formats:

| Format    | A line is                                | Comments, empty lines |
|-----------|------------------------------------------|-----------------------|
| `entries` | `key -> value`, split at the first `->`  | left out              |
| `lines`   | text                                     | left out              |
| `text`    | untouched, together with all other lines | stay                  |

**Functions** are blocks of a kind that the program does not know. The kind is the language: `sh` and `bash` run in bash, `python` and `py` in python3, and any other name is a program that gets the code on its standard input.

**Order.** A definition can stand before or after its use. If a name is defined twice, the later definition counts. Variables, lists, maps and functions share their names. Blocks have names of their own.

**Include.** `!:.include=keys.AKUTEN, ~/more.AKUTEN.:!` reads the definitions of other files at this place. The name `include` is reserved. Paths are absolute, start with `~/`, or are relative to the folder of this file. The files have to end in `.AKUTEN` and must not include each other in a circle. References in the paths can only use what was defined before.

## Values

- **References** are replaced in variables, lists, `entries` and `lines`. In prose, only `!:=name=:!` and `!:$name$:!` are references.
- A **`$name` that is not defined** stays as it is, so `$HOME` still reaches a shell. The same goes for a name inside of its own value: `!:=PATH=$PATH:/bin=:!`.
- A **`!:=name=:!` or `!:$name$:!` that is not defined** is a mistake. Inside of a variable, use `!:$name$:!`, since the value would end at the `=:!` of the other.
- `$name` stops at a dot or hyphen. Names with these need `!:$theme.bg$:!` or `!:=theme.bg=:!`.
- A **list item** is the name of a variable, or else text. An item with a comma in it needs a variable.
- A **list used as text** is joined with `, `.
- References can be 8 levels deep.

**A function used as a value** becomes what it prints, without spaces at the end. It is a mistake if it does not exit with 0, prints more than 1 MiB, or takes longer than the limit of the reader (10 seconds in `akuten`). It runs once at most. Variables and lists are in its environment under their names, with the items of lists on separate lines. In bash, lists without a dot or hyphen in their name are arrays, and maps are associative arrays: `${theme[bg]}`. In other languages, a map is one variable with lines of `key=value`. References to functions are not replaced in there.

**Functions can run any command.** A reader must not run them unless its user asked for it, and never because a file was opened. Without that, a value that needs a function is a mistake. In `entries` and `lines` the reference stays as `!:=name=:!`, so that a program can run the function later, for example when a key is pressed.

**Mistakes** are reported with file and line. The definition or line is left out, and everything else is read as usual.

**Rendering** shows a document with its values: a variable as its value, lists and blocks as nothing, a mistake as `Error`.

## Statements

Conditions, loops and calls decide which lines a file has. They work between definitions as well as inside of blocks of the formats `entries` and `lines`, and can contain each other. Their marks stand on lines of their own, with any indentation.

They are carried out from top to bottom while the file is read. So unlike values, **they only see what is defined above them.**

### Conditions

```
!:? $USER == "puppy" && $OS != "darwin"
  !:=isAllowed=true=:!
|:? $level >= 3
  !:=isAllowed=true=:!
|:?
  !:=isAllowed=false=:!
?:!
```

`!:?` is if, `|:?` with a condition is else if, `|:?` alone is else, and `?:!` ends it. The first part whose condition holds counts, and nothing of the others does.

| In a condition               | It is                                                                           |
|------------------------------|---------------------------------------------------------------------------------|
| `==` `!=`                    | the same or not: as numbers if both are, so `1.0 == 1`, or else letter by letter |
| `<` `<=` `>` `>=`            | comparison of numbers. Anything else is a mistake                               |
| `&&` `\|\|` `!` `( )`        | and, or, not, grouping. `&&` goes before `\|\|`                                 |
| `"text"`                     | text with spaces or operators, with `\"` and `\\` for `"` and `\`. `$name` is replaced |
| `text`                       | the same without spaces and operators                                           |
| `$name`                      | a value. If the file does not define it, the environment variable, or else nothing |
| `$OS`                        | without such a variable: the system in lower case, `linux` or `darwin`          |

A value alone does not hold if it is empty, `off`, `no`, `false` or `0`. After a mistake in a condition, no part counts.

### Loops

```
!:.workspaces=1, 2, 3, 4.:!

!:< spaces:keys
  !:@ ws in workspaces
    Super + !:$ws$:! -> switch_workspace !:$ws$:!
  @:!
>:!
```

The lines are repeated for each item of a list. The source can also be a variable with commas, or a map: `!:@ key in theme` goes through its keys, and `!:@ key, value in theme` through both.

The name only exists inside of the loop. `!:$ws$:!` is replaced everywhere in it, also in names of definitions, in prose and in code of functions. In values and lines of blocks, `$ws` works too. Comments, code between backticks, and code spans in prose stay as they are.

### Maps

```
!:{ theme =
  bg     -> #1e1e2e
  accent -> $blue
}:!
!:=color.background=!:$theme.bg$:!=:!
```

Every line is `key -> value`, and gives a variable `theme.bg`. Keys consist of letters, digits, `_`, `-` and `.`. The other way round, every variable or list called `theme.something` belongs to the map. A second map of the same name adds to the first.

A map is also a short way to write options: with a program that knows `bar.height`, `!:{ bar =` with the line `height -> 28` sets it.

### Functions of the language

```
!:( launch(app, workspace)
  workspace !:$workspace$:! -> exec !:$app$:!
):!

!:< start:rules
  !:> launch("firefox", 2) <:!
>:!
```

- A call that is all of a line is replaced by the lines of the function. These can be anything: definitions, entries, statements, more calls.
- A call inside of a line, `!:=title=!:> bold($name) <:!=:!`, is replaced by the one line that the function gives. More than one is a mistake.
- Values are separated by commas. With `"` around them, they can contain commas and parentheses. There have to be as many as parameters.
- Parameters work like the names of loops. A function does not see those of its caller. Functions have names of their own, and cannot be defined inside of blocks.

They only put text together, so unlike functions in `sh` or `python`, they need no permission to run.

### Limits

Statements and calls can be 200 levels deep, and together with references produce 64 MiB. A statement without an end is a mistake, and nothing after its beginning counts.

## Schemas

A schema says what a program accepts. It is an AKUTEN file with two kinds of blocks, `options` and `kinds`:

```
;; AKUTEN 1
!:< bar:options
  bar.edge     -> top|bottom, default=top
  bar.height   -> integer, min=16, max=200, default=32
  bar.modules  -> list, default=title, clock
  clock.format -> text, required
  env.*        -> text
>:!

!:< blocks:kinds
  keys    -> entries
  startup -> lines
>:!
```

| Type                   | Accepts                                       | In JSON                  |
|------------------------|-----------------------------------------------|--------------------------|
| `text`                 | anything                                      | string                   |
| `switch`               | `on` `yes` `true` `1`, `off` `no` `false` `0` | boolean                  |
| `integer`              | `5` `-10`, up to 18 digits                    | number                   |
| `number`               | `0.8` `1` `-0.05` `1e3`                       | number                   |
| `color`                | `#ff2a54`, or `#ff2a54cc` with transparency   | string                   |
| `left\|right`          | one of these words, in upper or lower case    | string, as in the schema |
| `list`, `list of TYPE` | items of that type; without one, `text`       | array                    |

After the type come rules, separated by commas:

- `min=` and `max=` for `integer` and `number`
- `required`: it is a mistake to leave the option out
- `default=`, always last, since everything after it is the default

`env.*` accepts every name that starts with `env.`. If several patterns fit, the longest one counts, and an exact name goes before all of them.

With a schema, these are mistakes: values of the wrong type, names with a dot that are not in it, and blocks whose kind is neither in it nor a language or installed program. Names without a dot are always allowed. An option with a wrong value gets its default.

## JSON

`akuten --json [--schema SCHEMA] FILE` prints:

```json
{
  "options":   {"bar.height": 28},
  "vars":      {"terminal": "kitty"},
  "lists":     {"fonts": ["Fira Code", "serif"]},
  "maps":      {"theme": {"bg": "#1e1e2e", "fonts": ["Mono"]}},
  "functions": {"greet": {"language": "sh", "body": "  echo hello\n"}},
  "blocks": {
    "apps":    {"kind": "keys", "file": "config.AKUTEN", "line": 9,
                "entries": [{"line": 10, "key": "Super + b", "value": "run firefox"}]},
    "daemons": {"kind": "startup", "file": "config.AKUTEN", "line": 13,
                "lines": [{"line": 14, "text": "waybar"}]},
    "looks":   {"kind": "style", "file": "config.AKUTEN", "line": 17, "text": "...\n"}
  },
  "errors":    [{"file": "config.AKUTEN", "line": 3, "message": "..."}]
}
```

- `options` has everything that is in the schema, with the defaults. `vars`, `lists` and `maps` have the rest. What is in a map is not in the other two, and conditions, loops and calls are already carried out. Without a schema, `options` and `blocks` are empty, and every block is in `functions`.
- Names keep their dots. They are not nested, because `fade.in` and `fade.in.opacity` can both exist.
- Mistakes are also printed on standard error, and make the exit status 1. The JSON is complete anyway: a program can use it and show the mistakes. If the file cannot be read or the schema has mistakes, there is no JSON.

## Nix packages

`mkPackage ./package.AKUTEN` gives the definitions to `stdenv.mkDerivation`:

| In the file                                                                                                                    | In Nix                                                                                        |
|--------------------------------------------------------------------------------------------------------------------------------|-----------------------------------------------------------------------------------------------|
| variable                                                                                                                       | string; `true` and `false` become booleans                                                    |
| list                                                                                                                           | list of strings                                                                               |
| `buildInputs`, `nativeBuildInputs`, `propagatedBuildInputs`, `propagatedNativeBuildInputs`, `checkInputs`, `nativeCheckInputs` | packages of nixpkgs, also `python3Packages.requests`                                          |
| name with dots, `meta.description`, or a map `meta` | nested attributes                                                                             |
| `src=./folder`                                                                                                                 | that folder, relative to the file                                                             |
| `src.url`, `src.hash`, …                                                                                                       | arguments of `fetchurl`, or of the function named by `src.fetcher`, such as `fetchFromGitHub` |
| `meta.license=mit`                                                                                                             | `lib.licenses.mit`                                                                            |
| `sh` function                                                                                                                  | a phase or hook, `installPhase`, `postInstall`                                                |

`$version` in a value is replaced if the file defines `version`, and `$out` stays for the build. Code of functions stays as it is, and sees the variables as usual in a build. Functions cannot be used as values, as nothing runs during evaluation. Conditions see the environment of a Nix build, where `$USER` is not you. For configs, pass what they need: `read { file = ./config.AKUTEN; env.USER = "puppy"; }`. Any mistake stops the build.

## Fish

`source akuten.fish FILE` makes an AKUTEN file the config of the fish shell. [fish/schema.AKUTEN](fish/schema.AKUTEN) is its schema:

| In the file | In fish |
|---|---|
| `env.NAME` | `set -gx NAME value` |
| `global.NAME`, `universal.NAME` | `set -g` and `set -U`, where every item of a list is a value of its own. An empty list sets the variable to nothing |
| list `shell.unset` | `set -e` for each |
| list `shell.path` | `fish_add_path -g` for each |
| `fish` function | a function, with `describe.NAME` as its description. Other languages are a mistake |
| `aliases` block, `ll -> eza -a` | `alias ll 'eza -a'` |
| `keys` block, `ctrl-w -> backward-kill-word` | `bind`, with everything that can follow the key there. `keys.MODE` is for one mode |
| `startup` block | code that runs at the end |

This table is also the order in which it happens. `$HOME` and other variables of fish work in the values of the first four, but `~` does not. In conditions, `$interactive` is `yes` in a terminal and `no` in scripts.

## Writing another reader

`src/akuten.c` can be built into any program, and [src/akuten.h](src/akuten.h) says how. If you need a reader of your own anyway, the files in [tests/cases](tests/cases) are for you: `NAME.AKUTEN` gives `NAME.json`, with `NAME.schema.AKUTEN` as schema if there is one. Paths are relative to that folder, and the wording of messages is free.
