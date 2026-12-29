#!/usr/bin/env python3
"""Akuma Tenshi (.AKUTEN): render documents, and read them as data. SPEC.md describes the language.

One file without dependencies, so that it can be copied into other projects.

    akuten.load("config.AKUTEN", schema="schema.AKUTEN")["options"]["panel.width"]
    akuten.render(text)

Functions in a file can run any command, so they only run with run=True.
"""

from __future__ import annotations

import argparse
import contextlib
import json
import math
import os
import re
import shutil
import signal
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path

NAME = r"[A-Za-z_][A-Za-z0-9_.]*"
TOKEN = re.compile(
    rf"(?P<code>`[^`]+`)|!:=(?P<ref>{NAME})=:!|!:=(?P<var>{NAME})=(?P<value>.*?)=:!"
    rf"|!:\.(?P<list>{NAME})=(?P<items>.*?)\.:!|(?P<bad>!:[=.].*)"
)
REF = re.compile(rf"!:=(?P<ref>{NAME})=:!|\$(?P<short>[A-Za-z0-9_]+)|\$\{{(?P<braced>[A-Za-z0-9_]+)\}}")
OPEN = re.compile(rf"!:<[ \t]*(?P<name>{NAME}):(?P<kind>[A-Za-z0-9_+.-]+)[ \t]*")
MAX_DEPTH = 8
TIMEOUT = 10  # seconds
NOT_RUN = "⟨not run⟩"
LANGUAGES = {"sh": "bash", "bash": "bash", "python": "python3", "py": "python3"}


class AkutenError(Exception):
    pass


@dataclass
class Item:
    type: str  # "var", "list", "function" or "block"
    value: str  # as written; for functions and blocks, their lines
    file: str
    line: int
    kind: str = ""  # of functions and blocks: the word after ":"


def _split(items: str) -> list[str]:
    return [item for part in items.split(",") if (item := part.strip())]


def _quote(text: str) -> str:
    return "'" + text.replace("'", "'\\''") + "'"


class Document:
    """The definitions of a file. Mistakes are collected in errors, and what they concern is left out."""

    def __init__(self, text: str, file: str = "-", kinds=(), run: bool = False, timeout: float = TIMEOUT) -> None:
        self.kinds, self.run, self.timeout = kinds, run, timeout
        self.items: dict[str, Item] = {}  # variables, lists and functions; a later definition replaces an earlier one
        self.blocks: dict[str, Item] = {}  # blocks of the given kinds, which have names of their own
        self.errors: list[dict] = []
        self._outputs: dict[str, str | None] = {}
        # What render shows, by line: text, or a function that returns text
        self.shown = self._read(text, file, ())

    def error(self, file: str, line: int, message: object) -> None:
        self.errors.append({"file": file, "line": line, "message": str(message)})

    def _define(self, name: str, item: Item) -> None:
        self.items.pop(name, None)
        self.items[name] = item
        self._outputs.clear()

    # Reading

    def _read(self, text: str, file: str, outer: tuple) -> list:
        lines = [line.rstrip("\r") for line in text.split("\n")]
        shown: list = []
        fence, i = False, 0
        while i < len(lines):
            line = lines[i]
            i += 1
            if line.startswith("```"):
                fence = not fence
            if fence or line.startswith("```") or line.lstrip().startswith(";;"):
                shown.append([line])
            elif not line.startswith("!:<"):
                parts, hidden = self._scan(line, file, i, outer)
                if not hidden:
                    shown.append(parts)
            elif not (block := OPEN.fullmatch(line)):
                self.error(file, i, "expected !:< name:kind")
                shown.append([line])
            elif (end := next((j for j in range(i, len(lines)) if lines[j].strip() == ">:!"), None)) is None:
                self.error(file, i, "no line with >:! ends this block")
                shown.append([line])
            else:
                name, kind = block["name"], block["kind"]
                body = "".join(line + "\n" for line in lines[i:end])
                if self.format(kind):
                    self.blocks.pop(name, None)
                    self.blocks[name] = Item("block", body, file, i, kind)
                else:
                    self._define(name, Item("function", body, file, i, kind))
                i = end + 1
        return shown

    def format(self, kind: str) -> str | None:
        """How to read blocks of this kind. "keys" also stands for "keys.anything". None: they are functions."""
        kinds = self.kinds
        return kinds.get(kind) or kinds.get(kind.split(".")[0]) if kinds else None

    def _scan(self, line: str, file: str, number: int, outer: tuple) -> tuple[list, bool]:
        parts: list = []
        position, has_list = 0, False
        for m in TOKEN.finditer(line):
            parts.append(line[position : m.start()])
            position = m.end()
            if m["bad"]:
                self.error(file, number, f"expected !:=name=value=:! or !:.name=item, item.:!: {m['bad']}")
            if m["code"] or m["bad"]:
                parts.append(m[0])
            elif m["ref"]:
                parts.append(lambda name=m["ref"]: self.value(name))
            else:
                name = m["var"] or m["list"]
                item = Item("var" if m["var"] else "list", (m["value"] if m["var"] else m["items"]).strip(), file, number)
                if m["list"]:
                    has_list = True
                elif name == "include":
                    parts.append(item.value)
                else:
                    parts.append(lambda name=name, item=item: self.expand(item.value, stack=(name,)))
                if name == "include":
                    self._include(item, outer)
                else:
                    self._define(name, item)
        parts.append(line[position:])
        # A line with nothing but lists disappears
        return parts, has_list and all(isinstance(p, str) and not p.strip() for p in parts)

    def _include(self, item: Item, outer: tuple) -> None:
        try:
            names = _split(self.expand(item.value))
        except AkutenError as err:
            self.error(item.file, item.line, err)
            return
        folder = Path(item.file).parent  # "." for standard input
        outer += (Path(item.file).resolve(),)
        for name in names:
            path = folder / (Path.home() / name[2:] if name.startswith("~/") else name)
            if path.suffix.lower() != ".akuten":
                self.error(item.file, item.line, f"{path} is not an .AKUTEN file")
            elif path.resolve() in outer:
                self.error(item.file, item.line, f"{path} includes itself")
            else:
                try:
                    self._read(_text(path), str(path), outer)
                except OSError as err:
                    self.error(item.file, item.line, f"cannot read {path}: {err.strerror}")

    # Values. With keep, functions do not run and references to them become !:=name=:!

    def expand(self, text: str, keep: bool = False, stack: tuple = ()) -> str:
        """Replaces references by what they stand for. A $name that is not defined stays: it is most likely meant
        for a shell."""

        def replace(m: re.Match) -> str:
            name = m["ref"] or m["short"] or m["braced"]
            if name in self.items and name not in stack:
                return self.value(name, keep, stack)
            if m["ref"]:
                raise AkutenError(f"{name} refers to itself" if name in stack else f"nothing is called {name}")
            return m[0]

        return REF.sub(replace, text)

    def value(self, name: str, keep: bool = False, stack: tuple = ()) -> str:
        item = self.items.get(name)
        if item is None:
            raise AkutenError(f"nothing is called {name}")
        if len(stack) >= MAX_DEPTH:
            raise AkutenError(f"too many references inside each other at {name}")
        if item.type == "list":
            return ", ".join(self.list(name, keep, stack))
        if item.type == "var":
            return self.expand(item.value, keep, (*stack, name))
        return f"!:={name}=:!" if keep else self._output(name, item)

    def list(self, name: str, keep: bool = False, stack: tuple = ()) -> list[str]:
        """An item is the name of a variable, or text."""
        out, stack = [], (*stack, name)
        for text in _split(self.items[name].value):
            item = self.items.get(text)
            is_var = item and item.type == "var" and text not in stack
            out.append(self.value(text, keep, stack) if is_var else self.expand(text, keep, stack))
        return out

    def _output(self, name: str, function: Item) -> str:
        if not self.run:
            raise AkutenError(f"the function {name} is needed, but functions were not allowed to run")
        if name not in self._outputs:
            self._outputs[name] = self._call(function)
        if (output := self._outputs[name]) is None:
            raise AkutenError(f"the function {name} failed or took over {self.timeout:g} seconds")
        return output

    def _call(self, function: Item) -> str | None:
        program = LANGUAGES.get(function.kind, function.kind)
        env, code = dict(os.environ), function.value
        for name, item in self.items.items():
            try:
                if item.type == "var":
                    env[name] = self.value(name, keep=True)
                elif item.type == "list":
                    items = self.list(name, keep=True)
                    env[name] = "\n".join(items)
                    if program == "bash" and "." not in name:
                        code = f"{name}=({' '.join(map(_quote, items))})\n{code}"
            except AkutenError:
                continue  # reported where the value is used
        try:
            process = subprocess.Popen([program, "-"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, env=env,
                                       encoding="utf-8", errors="replace", start_new_session=True)
        except (OSError, ValueError):
            return None
        try:
            output = process.communicate(code, self.timeout)[0]
        except BaseException as err:
            # The whole group, as programs started by the function would keep the pipe open
            with contextlib.suppress(ProcessLookupError):
                os.killpg(process.pid, signal.SIGKILL)
            process.communicate()
            if isinstance(err, subprocess.TimeoutExpired):
                return None
            raise
        return output.rstrip() if process.returncode == 0 else None

    def block(self, item: Item) -> dict:
        """A block as data. Without run, references to functions stay in it, for the program to deal with."""
        form = self.format(item.kind)
        out: dict = {"kind": item.kind, "file": item.file, "line": item.line}
        if form == "text":
            return {**out, "text": item.value}
        rows = out[form] = []
        for number, line in enumerate(item.value.split("\n"), item.line + 1):
            if not (line := line.strip()) or line.startswith(";;"):
                continue
            try:
                if form == "lines":
                    rows.append({"line": number, "text": self.expand(line, not self.run)})
                    continue
                key, arrow, value = (part.strip() for part in line.partition("->"))
                if not (key and arrow and value):
                    raise AkutenError(f'expected key -> value, not "{line}"')
                rows.append({"line": number, "key": self.expand(key, not self.run), "value": self.expand(value, not self.run)})
            except AkutenError as err:
                self.error(item.file, number, err)
        return out


# Schemas

SWITCH = {"on": True, "yes": True, "true": True, "1": True, "off": False, "no": False, "false": False, "0": False}
WANT = {"switch": "on or off", "integer": "a whole number", "number": "a number", "color": "a color such as #ff2a54"}
FORMATS = ("entries", "lines", "text")


@dataclass
class Option:
    type: str = "text"  # switch, integer, number, color, text, or words as in "left|right"
    is_list: bool = False
    limits: dict[str, float] = field(default_factory=dict)  # "min" and "max"
    required: bool = False
    default: object = None

    def convert(self, name: str, value: str) -> object:
        if self.is_list:
            return [self._convert(name, item) for item in _split(value)]
        return self._convert(name, value)

    def _convert(self, name: str, value: str) -> object:
        out: object = None
        want = WANT.get(self.type)
        if self.type == "text":
            return value
        if "|" in self.type:
            words = _words(self.type)
            out = {word.lower(): word for word in words}.get(value.lower())
            want = " or ".join(words)
        elif self.type == "switch":
            out = SWITCH.get(value.lower())
        elif self.type == "color":
            out = value if re.fullmatch(r"#([0-9a-fA-F]{6}|[0-9a-fA-F]{8})", value) else None
        elif self.type == "integer":
            out = int(value) if re.fullmatch(r"[+-]?[0-9]{1,18}", value) else None
        elif re.fullmatch(r"[+-]?([0-9]+\.?[0-9]*|\.[0-9]+)([eE][+-]?[0-9]+)?", value):
            out = number if math.isfinite(number := float(value)) else None
        low, high = self.limits.get("min", -math.inf), self.limits.get("max", math.inf)
        if self.limits:
            want = f"{want}{f' from {low:g}' if 'min' in self.limits else ''}{f' up to {high:g}' if 'max' in self.limits else ''}"
        if out is None or (self.limits and not low <= out <= high):
            raise AkutenError(f'{name} needs {want}, not "{value}"')
        return out


def _words(text: str) -> list[str]:
    return [word for part in text.split("|") if (word := part.strip())]


def _option(name: str, text: str) -> Option:
    """A line of an options block: "integer, min=1, default=5". The default comes last, as it may contain commas."""
    head, *default = re.split(r"(?:^|,)\s*default\s*=", text, maxsplit=1)
    kind, *rest = _split(head) or [""]
    option = Option(kind)
    if kind == "list" or kind.startswith("list of "):
        option = Option(kind[8:].strip() or "text", is_list=True)
    if option.type != "text" and option.type not in WANT and len(_words(option.type)) < 2:
        raise AkutenError(f'{name}: unknown type "{kind}"')
    for part in rest:
        key, _, value = (p.strip() for p in part.partition("="))
        if part == "required":
            option.required = True
        elif key in ("min", "max") and option.type in ("integer", "number"):
            option.limits[key] = Option("number").convert(f"{key} of {name}", value)
        else:
            raise AkutenError(f'{name}: unknown rule "{part}"')
    if (default or option.required) and name.endswith(".*"):
        raise AkutenError(f"{name} stands for many options, it cannot be required or have a default")
    if default and option.required:
        raise AkutenError(f"{name} is required, so its default is never used")
    if default:
        option.default = option.convert(f"the default of {name}", default[0].strip())
    return option


class Schema:
    """Which options and blocks a program knows. Written in AKUTEN as well, see SPEC.md."""

    def __init__(self, text: str, file: str = "-") -> None:
        self.options: dict[str, Option] = {}
        self.kinds: dict[str, str] = {}
        doc = Document(text, file, {"options": "entries", "kinds": "entries"})
        for item in doc.items.values():
            if item.type == "function":
                doc.error(item.file, item.line, f'expected a block of the kind options or kinds, not "{item.kind}"')
        for item in doc.blocks.values():
            for entry in doc.block(item)["entries"]:
                name, value = entry["key"], entry["value"]
                try:
                    if item.kind == "options":
                        if not re.fullmatch(rf"{NAME}(\.\*)?", name) or name == "include":
                            raise AkutenError(f'"{name}" cannot be the name of an option')
                        self.options[name] = _option(name, value)
                    elif value in FORMATS:
                        self.kinds[name] = value
                    else:
                        raise AkutenError(f"{name} needs {' or '.join(FORMATS)}, not \"{value}\"")
                except AkutenError as err:
                    doc.error(item.file, entry["line"], err)
        if doc.errors:
            raise AkutenError("mistakes in the schema:\n" + "\n".join(map(message, doc.errors)))

    def option(self, name: str) -> Option | None:
        """The option of this name, or the longest pattern such as "env.*" that covers it."""
        patterns = [p for p in self.options if p.endswith(".*") and name.startswith(p[:-1]) and len(name) > len(p) - 1]
        return self.options.get(name) or self.options.get(max(patterns, key=len, default=""))


# What programs use


def _text(path: str | Path) -> str:
    return Path(path).read_text(encoding="utf-8-sig", errors="replace")


def message(error: dict) -> str:
    return f"{error['file']}:{error['line']}: {error['message']}"


def load(path: str | Path, schema: str | Path | None = None, run: bool = False, timeout: float = TIMEOUT) -> dict:
    """Reads a file as data, see "JSON" in SPEC.md. Raises OSError if the file or its schema cannot be read, and
    AkutenError for mistakes in the schema. Mistakes in the file itself are in ["errors"]."""
    return loads(_text(path), str(path), schema, run, timeout)


def loads(text: str, file: str = "-", schema: str | Path | None = None, run: bool = False, timeout: float = TIMEOUT) -> dict:
    """The same for text. Included files are relative to the folder of file."""
    rules = Schema(_text(schema), str(schema)) if schema else None
    doc = Document(text, file, rules.kinds if rules else {}, run, timeout)
    options: dict = {}
    vars_: dict = {}
    lists: dict = {}
    functions: dict = {}
    for name, item in doc.items.items():
        try:
            if item.type == "function":
                functions[name] = {"language": item.kind, "body": item.value}
                if rules and item.kind not in LANGUAGES and not shutil.which(item.kind):
                    raise AkutenError(f'unknown kind of block "{item.kind}"')
            elif option := rules and rules.option(name):
                if item.type == "list" and option.is_list:
                    options[name] = [option._convert(name, value) for value in doc.list(name)]
                else:
                    options[name] = option.convert(name, doc.value(name).strip())
            elif rules and "." in name:
                raise AkutenError(f"unknown option {name}")
            elif item.type == "list":
                lists[name] = doc.list(name)
            else:
                vars_[name] = doc.value(name)
        except AkutenError as err:
            doc.error(item.file, item.line, err)
    for name, option in rules.options.items() if rules else ():
        if option.required and name not in doc.items:
            doc.error(file, 1, f"{name} is missing")
        elif option.default is not None:
            options.setdefault(name, option.default)
    blocks = {name: doc.block(item) for name, item in doc.blocks.items()}
    return {"options": options, "vars": vars_, "lists": lists, "functions": functions, "blocks": blocks, "errors": doc.errors}


def _render(text: str, file: str, run: bool) -> tuple[str, Document]:
    doc = Document(text, file, run=run)

    def show(part) -> str:
        if isinstance(part, str):
            return part
        try:
            return part()
        except AkutenError:
            return "Error"

    if not run:  # a function that did not run is no mistake here
        doc._output = lambda name, function: NOT_RUN
    return "\n".join("".join(map(show, parts)) for parts in doc.shown), doc


def render(text: str, file: str = "-", run: bool = False) -> str:
    """The document as plain text, with values in place of the syntax."""
    return _render(text, file, run)[0]


# Command line

IMAGE = re.compile(r"!\[([^\]\n]*)\]\(([^)\n]+)\)")


def _image_command(path: str) -> list[str] | None:
    columns, rows = shutil.get_terminal_size()
    if shutil.which("chafa"):  # chafa picks kitty, iterm, sixel or text blocks by itself
        return ["chafa", "-s", f"{columns}x{max(rows // 2, 10)}", path]
    if shutil.which("kitten") and os.environ.get("KITTY_WINDOW_ID"):
        return ["kitten", "icat", "--align", "left", path]
    return None


def _print_with_images(result: str, folder: str) -> None:
    fence = False
    for line in result.split("\n"):
        fence = fence != line.startswith("```")
        shown = []

        def replace(m: re.Match) -> str:
            path = os.path.join(folder, m[2])
            if fence or "://" in m[2] or not os.path.isfile(path) or not _image_command(path):
                return m[0]
            shown.append(path)
            return ""

        text = IMAGE.sub(replace, line)
        if text.strip() or not shown:
            print(text)
        sys.stdout.flush()
        for path in shown:
            subprocess.run(_image_command(path))


def main() -> None:
    ap = argparse.ArgumentParser(prog="akuten", description="Render an .AKUTEN file to plain text, or read it as data.")
    ap.add_argument("file", nargs="?", default="-", help="file to read, or - for standard input")
    ap.add_argument("--json", action="store_true", help="print the definitions as JSON; the exit status is 1 if there are mistakes")
    ap.add_argument("--check", action="store_true", help="only report mistakes; the exit status is 1 if there are any")
    ap.add_argument("--schema", metavar="FILE", help="with --json or --check: the options and blocks that the file may have")
    ap.add_argument("--run", action="store_true", help="run functions (they can run any command: only for files you trust)")
    ap.add_argument("--images", action=argparse.BooleanOptionalAction, default=None,
                    help="draw local images in the terminal with chafa (or kitty's icat); default: on for a terminal")
    args = ap.parse_args()
    if args.schema and not (args.json or args.check):
        ap.error("--schema needs --json or --check")
    try:
        text = sys.stdin.read() if args.file == "-" else _text(args.file)
        if args.json or args.check:
            data = loads(text, args.file, args.schema, args.run)
            if args.json:
                json.dump(data, sys.stdout, ensure_ascii=False, indent=2)
                print()
            for error in data["errors"]:
                print(message(error), file=sys.stderr)
            sys.exit(1 if data["errors"] else 0)
    except (OSError, AkutenError) as err:
        sys.exit(f"akuten: {err}")

    result, doc = _render(text, args.file, args.run)
    if args.images if args.images is not None else sys.stdout.isatty():
        _print_with_images(result, os.path.dirname(os.path.abspath(args.file)) if args.file != "-" else os.getcwd())
    else:
        sys.stdout.write(result)
    sys.stdout.flush()
    for error in doc.errors:
        print(message(error), file=sys.stderr)
    if not args.run and any(item.type == "function" for item in doc.items.values()):
        print("akuten: functions were not run; use --run to run them", file=sys.stderr)


if __name__ == "__main__":
    main()
