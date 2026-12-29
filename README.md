<div align="center">

<img src="share/akuma.svg" alt="" width="96" />

# Akuma Tenshi

**悪魔 天使 · one readable file for notes, configs and packages**

</div>

```
;; AKUTEN 2
# My bar
I like it thin: !:=bar.height=28=:! pixels.

!:.workspaces=1, 2, 3.:!
!:{ theme =
  bg -> #1d1723
}:!

!:? $USER == "puppy"
  !:=terminal=kitty=:!
|:?
  !:=terminal=xterm=:!
?:!

!:< apps:keys
  Super + Return -> run $terminal
  !:@ ws in workspaces
    Super + $ws -> workspace $ws
  @:!
>:!
```

An `.AKUTEN` file is a document with definitions in it. People read the text, programs read the `!:` parts. [SPEC.md](SPEC.md) describes the whole language, and [this example](examples/documents/Features.AKUTEN) shows all of it.

| Folder | |
|---|---|
| [src/](src) | the reader, in C without dependencies: a library and the `akuten` command |
| [python/](python) | the same for Python |
| [nix/lib.nix](nix/lib.nix) | packages and configs in Nix |
| [fish/](fish) | configs of the fish shell |
| [editors/](editors) | syntax highlighting for ten editors and tools, and the Akuma theme |
| [examples/](examples) | [documents](examples/documents), a [config](examples/config/config.AKUTEN) with its [schema](examples/config/schema.AKUTEN), a [package](examples/package/package.AKUTEN) |
| [tests/cases/](tests/cases) | inputs and results to test other readers |

## Install

### NixOS

```nix
# flake.nix
inputs.akuma = {
  url = "github:silrypboltec/AKUTEN";
  inputs.nixpkgs.follows = "nixpkgs";
};
```

```nix
# configuration.nix, with specialArgs = { inherit inputs; }
{ inputs, pkgs, ... }:
{
  environment.systemPackages = [ inputs.akuma.packages.${pkgs.stdenv.hostPlatform.system}.default ];
  # NixOS only links some folders of share into the system. These are for the editors.
  environment.pathsToLink = [
    "/share/nvim"
    "/share/gtksourceview-5"
    "/share/org.kde.syntax-highlighting"
    "/share/vscode"
    "/share/bat"
    "/share/kitty"
    "/share/akuten"
  ];
}
```

This gives you the `akuten` command and the file type with its icon. Neovim, Kate and GNOME Text Editor highlight `.AKUTEN` files from then on. The others need [one more step](#in-your-editor), with files that are now in `/run/current-system/sw/share`.

### Anywhere else

```sh
nix profile install github:silrypboltec/AKUTEN    # everything, with Nix
make                                              # only the command, as build/akuten, and build/libakuten.a
pip install ./python                              # the Python module, which needs the command
```

It runs on Linux and macOS.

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

**2.** Read the config. In C, with `src/akuten.c` and `src/akuten.h` in your program:

```c
char *why;
Akuten *file = akuten_load("config.AKUTEN", &(AkutenOptions){.schema = "schema.AKUTEN"}, &why);
if (!file)
	return puts(why), 1;
const AkutenValue *options = akuten_get(akuten_root(file), "options");
printf("%lld\n", akuten_get(options, "bar.height")->integer); /* checked, or the default */
akuten_free(file);
```

In Python:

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
  inputs.akuma.url = "github:silrypboltec/AKUTEN";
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

## In fish

```
!:=env.EDITOR=nvim=:!
!:< files:aliases
  ll -> eza --icons -a
>:!
!:< mkcd:fish
    mkdir -p $argv[1]; and cd $argv[1]
>:!
```

This is all that `config.fish` needs. On NixOS, the folder is `/run/current-system/sw/share/akuten/fish`:

```fish
source /path/to/akuten/fish/akuten.fish ~/.config/fish/fish.AKUTEN
```

It needs `akuten` and `jq`. [SPEC.md](SPEC.md#fish) describes the options and blocks.

## In your editor

There are two separate things in [editors/](editors):

- **Syntax highlighting:** the editor recognizes `.AKUTEN` files, and colors names, values, references, statements and so on. It works with every color scheme you use.
- **The Akuma theme:** a dark color scheme for the whole editor and all languages. It is optional.

| Program | Highlighting | Theme |
|---|---|---|
| Emacs | add [editors/emacs](editors/emacs) to `load-path`, then `(load "akuten-mode-autoloads")` | `(load-theme 'akuma t)` |
| Neovim | nothing on NixOS. Else copy the folders in [editors/vim](editors/vim) to `~/.config/nvim` | `:colorscheme akuma` |
| Vim | copy the same folders to `~/.vim` | the same, with `:set termguicolors` in a terminal |
| VS Code, VSCodium | `code --install-extension akuten.vsix`, or `codium`. The file is in `share/vscode`, or made by `make build/akuten.vsix` | pick Akuma under Color Theme |
| JetBrains | Settings, Editor, TextMate Bundles: add [editors/vscode](editors/vscode) | none |
| Kate, KWrite, KDevelop | nothing on NixOS. Else copy [akuten.xml](editors/kate/akuten.xml) to `~/.local/share/org.kde.syntax-highlighting/syntax` | `akuma.theme`, to `themes` next to it |
| GNOME Text Editor | nothing on NixOS. Else copy [akuten.lang](editors/gtksourceview/akuten.lang) to `~/.local/share/gtksourceview-5/language-specs` | `akuma.xml`, to `styles` next to it |
| Sublime Text | copy `akuten.sublime-syntax` of [editors/sublime](editors/sublime) to `Packages/User` | `Akuma.tmTheme`, to the same place |
| bat | copy `akuten.sublime-syntax` to `~/.config/bat/syntaxes`, then `bat cache --build` | `Akuma.tmTheme`, to `~/.config/bat/themes`, and `--theme Akuma` |
| nano | `include "/path/to/akuten.nanorc"` in `~/.config/nano/nanorc` | in the same file |
| kitty | none, as it is a terminal | `include /path/to/akuma.conf` in `kitty.conf` |

The colors of the theme come from [editors/palette.AKUTEN](editors/palette.AKUTEN).

In Emacs, `C-c C-r` shows the values in place of the syntax, and asks before it runs functions. `C-c C-o` opens a link, and `C-c C-i` shows or hides images. In Vim, `:AkutenRender` shows the document with its values in a new window. Both need the `akuten` command.

## Tests

```sh
make check
emacs -Q --batch -L editors/emacs -l tests/akuten-mode-test.el
nix flake check
```

## License

[GPL 3 or later](LICENSE)
