# SPDX-License-Identifier: GPL-3.0-or-later
"""Akuma Tenshi (.AKUTEN) for Python. It asks the akuten program, which has to be installed.

    akuten.load("config.AKUTEN", schema="schema.AKUTEN")["options"]["panel.width"]
    akuten.render(text)

Functions in a file can run any command, so they only run with run=True.
"""

from __future__ import annotations

import json
import os
import subprocess
from pathlib import Path

PROGRAM = os.environ.get("AKUTEN", "akuten")


class AkutenError(Exception):
    """The file or its schema cannot be read, or the schema has mistakes."""


def _call(file: str, options: list[str], run: bool, text: str | None = None) -> str:
    command = [PROGRAM, *options, *(["--run"] if run else []), "--", file]
    done = subprocess.run(command, input=text, stdout=subprocess.PIPE, stderr=subprocess.PIPE, encoding="utf-8")
    if done.returncode and not done.stdout:  # with mistakes in the file there is output anyway
        raise AkutenError(done.stderr.strip().removeprefix("akuten: ") or f"akuten ended with {done.returncode}")
    return done.stdout


def _options(schema: str | Path | None, timeout: float | None) -> list[str]:
    return ["--json", *(["--schema", str(schema)] if schema else []), *(["--timeout", str(timeout)] if timeout else [])]


def load(path: str | Path, schema: str | Path | None = None, run: bool = False, timeout: float | None = None) -> dict:
    """Reads a file as data, see "JSON" in SPEC.md. Mistakes in it are in ["errors"]."""
    path = str(path)
    return json.loads(_call(f"./{path}" if path == "-" else path, _options(schema, timeout), run))


def loads(text: str, schema: str | Path | None = None, run: bool = False, timeout: float | None = None) -> dict:
    """The same for text. Files that it includes are relative to the current folder."""
    return json.loads(_call("-", _options(schema, timeout), run, text))


def render(text: str, run: bool = False) -> str:
    """The document with its values in place of the syntax."""
    return _call("-", ["--no-images"], run, text)


def message(error: dict) -> str:
    return f"{error['file']}:{error['line']}: {error['message']}"
