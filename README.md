<div align="center">

<img src="share/akuma.svg" alt="" width="96" />

# Akuma Tenshi

**悪魔 天使 · one readable file for notes, configs and packages**

</div>

```
;; AKUTEN 1
# My bar
I like it thin: !:=bar.height=28=:! pixels.

!:=terminal=kitty=:!

!:< apps:keys
  Super + Return -> run $terminal
>:!
```

An `.AKUTEN` file is a document with definitions in it. People read the text, programs read the `!:` parts. [SPEC.md](SPEC.md) describes the whole language.

| Folder | |
|---|---|
| [akuten.py](akuten.py) | the reader: a command and a Python module, without dependencies |
| [nix/lib.nix](nix/lib.nix) | packages and configs in Nix |
| [emacs/](emacs), [share/](share) | Emacs mode, file type, icon, template |
| [examples/](examples) | a [document](examples/documents/Groceries.AKUTEN), a [config](examples/config/config.AKUTEN) with its [schema](examples/config/schema.AKUTEN), a [package](examples/package/package.AKUTEN) |
| [tests/cases/](tests/cases) | inputs and results to test readers in other languages |

## Install

```sh
nix build                    # everything, in ./result
pip install .                # only the command and the Python module
```

Or copy `akuten.py`. It needs Python 3.11 on Linux or macOS.

## The command

```sh
akuten notes.AKUTEN                                     # show it, with values in place
akuten --run notes.AKUTEN                               # also run its functions
akuten --check --schema schema.AKUTEN config.AKUTEN     # report mistakes
akuten --json  --schema schema.AKUTEN config.AKUTEN     # read it as data
```

Functions can run any command, so nothing runs without `--run`. Only use it with files you trust.

## As the config of a program

**1.** Write down what your program accepts, in `schema.AKUTEN`:

```
!:< bar:options
  bar.edge   -> top|bottom, default=top
  bar.height -> integer, min=16, default=32
>:!
!:< blocks:kinds
  keys -> entries
>:!
```

**2.** Read the config. In Python:

```python
import akuten

config = akuten.load("config.AKUTEN", schema="schema.AKUTEN")
config["options"]["bar.height"]          # 28, checked, or the default
config["blocks"]["apps"]["entries"]      # [{"line": 8, "key": "Super + Return", "value": "run kitty"}]
for error in config["errors"]:
    print(akuten.message(error))         # config.AKUTEN:3: bar.height needs a whole number from 16, not "x"
```

In any other language, run `akuten --json` and read the JSON. In JavaScript:

```js
const { spawnSync } = require("node:child_process");
const { stdout } = spawnSync("akuten", ["--json", "--schema", "schema.AKUTEN", "config.AKUTEN"]);
const config = JSON.parse(stdout);
```

## In Nix

```
;; AKUTEN 1
!:=pname=hello=:!
!:=version=2.12.1=:!
!:=src.url=mirror://gnu/hello/hello-$version.tar.gz=:!
!:=src.hash=sha256-jZkUKv2SV28wsM18tCqNxoCZmLxdYH2Idh9RLibH2yA==:!
!:=meta.license=gpl3Plus=:!
```

```nix
{
  inputs.akuma.url = "path:/path/to/AkumaTenshi";
  outputs = { nixpkgs, akuma, ... }:
    let
      pkgs = nixpkgs.legacyPackages.x86_64-linux;
      akuten = akuma.lib pkgs;
    in {
      packages.x86_64-linux.hello = akuten.mkPackage ./package.AKUTEN;
      # akuten.read { file = ./config.AKUTEN; schema = ./schema.AKUTEN; } gives the JSON as attributes
    };
}
```

Both build a small derivation during evaluation (import from derivation). That works in your own flakes, but not in nixpkgs.

## In Emacs

The Nix package installs `akuten-mode`. Otherwise, add [emacs/](emacs) to `load-path` and `(require 'akuten-mode)`.

| Key | |
|---|---|
| `C-c C-r` | show values in place of the syntax, or the source again. Asks before it runs a function |
| `C-c C-o`, middle click | open the link |
| `C-c C-i` | show or hide images |

## Tests

```sh
python3 tests/test_akuten.py
emacs -Q --batch -L emacs -l tests/akuten-mode-test.el
nix flake check
```
