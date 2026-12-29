# The Akuma Tenshi Language

Version 1. Files are UTF-8 text with any name that ends in `.AKUTEN`; upper and lower case of the ending do not matter.

An AKUTEN file is a document that people read, with definitions in it that programs read. A program decides what the definitions mean. This text describes what is the same everywhere.

- [Documents](#documents): headings, tasks, links
- [Definitions](#definitions): variables, lists, blocks, functions
- [Values](#values): what references become
- [Schemas](#schemas): what a program accepts
- [JSON](#json): how other languages read AKUTEN
- [Nix packages](#nix-packages)
- [Writing another reader](#writing-another-reader)

## Documents

The first line may be `;; AKUTEN 1`. It lets tools detect the type without the file name.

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

**Names** consist of letters, digits, `_` and `.`, and start with a letter or `_`. By convention, a name with a dot belongs to the program (`border.width`), and one without a dot is a variable that the author made up.

**Variables and lists** stand anywhere in a line, also several of them, and end on that line. Spaces around the value do not count. The value ends at the first `=:!` or `.:!`.

**Blocks** start with `!:<` at the beginning of a line, and end with a line that has only `>:!`:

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

**Order.** A definition can stand before or after its use. If a name is defined twice, the later definition counts. Variables, lists and functions share their names. Blocks have names of their own.

**Include.** `!:.include=keys.AKUTEN, ~/more.AKUTEN.:!` reads the definitions of other files at this place. The name `include` is reserved. Paths are absolute, start with `~/`, or are relative to the folder of this file. The files have to end in `.AKUTEN` and must not include each other in a circle. References in the paths can only use what was defined before.

## Values

- **References** are replaced in variables, lists, `entries` and `lines`. In prose, only `!:=name=:!` is a reference.
- A **`$name` that is not defined** stays as it is, so `$HOME` still reaches a shell. The same goes for a name inside of its own value: `!:=PATH=$PATH:/bin=:!`.
- A **`!:=name=:!` that is not defined** is a mistake. It cannot be used inside of a variable, whose value would end at the `=:!`.
- `$name` stops at a dot. Names with dots can only be referred to with `!:=a.b=:!`.
- A **list item** is the name of a variable, or else text. An item with a comma in it needs a variable.
- A **list used as text** is joined with `, `.
- References can be 8 levels deep.

**A function used as a value** becomes what it prints, without spaces at the end. It is a mistake if it does not exit with 0, or takes longer than the limit of the reader (10 seconds in `akuten`). It runs once at most. Variables and lists are in its environment under their names, with the items of lists on separate lines. In bash, lists without a dot in their name are arrays. References to functions are not replaced in there.

**Functions can run any command.** A reader must not run them unless its user asked for it, and never because a file was opened. Without that, a value that needs a function is a mistake. In `entries` and `lines` the reference stays as `!:=name=:!`, so that a program can run the function later, for example when a key is pressed.

**Mistakes** are reported with file and line. The definition or line is left out, and everything else is read as usual.

**Rendering** shows a document with its values: a variable as its value, lists and blocks as nothing, a mistake as `Error`.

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

- `options` has everything that is in the schema, with the defaults. `vars` and `lists` have the rest. Without a schema, `options` and `blocks` are empty, and every block is in `functions`.
- Names keep their dots. They are not nested, because `fade.in` and `fade.in.opacity` can both exist.
- Mistakes are also printed on standard error, and make the exit status 1. The JSON is complete anyway: a program can use it and show the mistakes. If the file cannot be read or the schema has mistakes, there is no JSON.

## Nix packages

`mkPackage ./package.AKUTEN` gives the definitions to `stdenv.mkDerivation`:

| In the file                                                                                                                    | In Nix                                                                                        |
|--------------------------------------------------------------------------------------------------------------------------------|-----------------------------------------------------------------------------------------------|
| variable                                                                                                                       | string; `true` and `false` become booleans                                                    |
| list                                                                                                                           | list of strings                                                                               |
| `buildInputs`, `nativeBuildInputs`, `propagatedBuildInputs`, `propagatedNativeBuildInputs`, `checkInputs`, `nativeCheckInputs` | packages of nixpkgs, also `python3Packages.requests`                                          |
| name with dots, `meta.description`                                                                                             | nested attributes                                                                             |
| `src=./folder`                                                                                                                 | that folder, relative to the file                                                             |
| `src.url`, `src.hash`, …                                                                                                       | arguments of `fetchurl`, or of the function named by `src.fetcher`, such as `fetchFromGitHub` |
| `meta.license=mit`                                                                                                             | `lib.licenses.mit`                                                                            |
| `sh` function                                                                                                                  | a phase or hook, `installPhase`, `postInstall`                                                |

`$version` in a value is replaced if the file defines `version`, and `$out` stays for the build. Code of functions stays as it is, and sees the variables as usual in a build. Functions cannot be used as values, as nothing runs during evaluation. Any mistake stops the build.

## Writing another reader

The files in [tests/cases](tests/cases) are for all readers: `NAME.AKUTEN` gives `NAME.json`, with `NAME.schema.AKUTEN` as schema if there is one. Paths are relative to that folder, and the wording of messages is free. For programs that only need options and blocks of their own, a reader can leave out rendering, schemas and `--json`, as long as it agrees on [Definitions](#definitions) and [Values](#values).
