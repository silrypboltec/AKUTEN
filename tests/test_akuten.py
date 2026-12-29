"""Run: python3 tests/test_akuten.py

The files in cases/ are for every reader of AKUTEN, in any language: NAME.AKUTEN has to give NAME.json, by the
rules of NAME.schema.AKUTEN if that exists. The wording of errors is free, their file and line are not.
With --update they are written anew. Check the difference then.
"""

import contextlib
import io
import json
import os
import re
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
import akuten  # noqa: E402

CASES = ROOT / "tests" / "cases"


def result(name: str) -> dict:
    schema = f"{name}.schema.AKUTEN"
    with contextlib.chdir(CASES):
        return akuten.load(f"{name}.AKUTEN", schema if os.path.exists(schema) else None)


def names() -> list[str]:
    return sorted(p.stem for p in CASES.glob("*.AKUTEN") if not p.stem.endswith(".schema"))


class Cases(unittest.TestCase):
    def test_cases(self):
        self.assertGreater(len(names()), 3)
        for name in names():
            with self.subTest(name):
                got, want = result(name), json.loads((CASES / f"{name}.json").read_text())
                for data in (got, want):
                    data["errors"] = [(e["file"], e["line"]) for e in data["errors"]]
                self.assertEqual(got, want)


class Functions(unittest.TestCase):
    TEXT = (
        "!:.sizes=base, it's.:!\n!:=base=20=:!\n!:.dotted.list=a.:!\n"
        '!:< size:sh\n  [ "${sizes[1]}" = "it\'s" ] && echo $((base + ${sizes[0]}))\n>:!\n'
        "!:< py:python\nimport os\nprint(os.environ['sizes'].split('\\n'))\n>:!\n"
        "!:< broken:sh\n  echo no; exit 1\n>:!\n"
    )

    def test_values(self):
        data = akuten.loads(self.TEXT + "!:=a=$size=:!\n!:=b=$py=:!\n!:=c=$broken=:!\n", run=True)
        self.assertEqual((data["vars"]["a"], data["vars"]["b"]), ("40", "['20', \"it's\"]"))
        self.assertNotIn("c", data["vars"])
        self.assertIn("broken failed", data["errors"][0]["message"])

    def test_nothing_runs_unasked(self):
        with tempfile.TemporaryDirectory() as folder:
            text = f"!:< f:sh\n  touch {folder}/ran\n>:!\n!:=v=$f=:! !:=f=:!\n"
            self.assertEqual(akuten.render(text), f"{akuten.NOT_RUN} {akuten.NOT_RUN}\n")
            self.assertEqual(akuten.loads(text)["errors"][0]["line"], 4)
            akuten.loads(text.replace("!:=v=$f=:!", ""), run=True)  # a reference in prose is only for render
            self.assertEqual(os.listdir(folder), [])
            akuten.render(text, run=True)
            self.assertEqual(os.listdir(folder), ["ran"])

    def test_timeout(self):
        start = time.monotonic()
        data = akuten.loads("!:< f:sh\n  sleep 30 & sleep 30\n>:!\n!:=v=$f=:!\n", run=True, timeout=0.3)
        self.assertLess(time.monotonic() - start, 5)
        self.assertEqual(len(data["errors"]), 1)


class Render(unittest.TestCase):
    def test_render(self):
        text = (
            "# T\r\n;; note\n`!:=x=1=:!` !:=x=1=:! !:=x=:! !:=no=:! $x\n!:.l=x, y.:!\n[!:.l=x, y.:!]\n"
            "!:=l=:! !:=z=$x$x=:!\n!:< k:keys\n  a -> b\n>:!\n```\n!:=x=:!\n```\n!:=open\nend"
        )
        self.assertEqual(akuten.render(text), "# T\n;; note\n`!:=x=1=:!` 1 1 Error $x\n[]\n1, y 11\n```\n!:=x=:!\n```\n!:=open\nend")


class SchemaMistakes(unittest.TestCase):
    def test_mistakes(self):
        lines = ("a -> intger", "a -> integer, min=x", "a -> integer, max=1, default=2", "a -> text, min=1", "a -> text, requird",
                 "a.* -> text, default=1", "a -> text, required, default=1", "a b -> text", "include -> text", "a -> x|")
        for line in lines:
            with self.subTest(line), self.assertRaisesRegex(akuten.AkutenError, r"-:2: "):
                akuten.Schema(f"!:< o:options\n{line}\n>:!\n")
        for text in ("!:< k:kinds\n  a -> table\n>:!\n", "!:< k:optoins\n  a -> text\n>:!\n"):
            with self.subTest(text), self.assertRaises(akuten.AkutenError):
                akuten.Schema(text)


class CommandLine(unittest.TestCase):
    def call(self, *args, **kwargs):
        return subprocess.run([sys.executable, ROOT / "akuten.py", *args], capture_output=True, text=True, **kwargs)

    def test_examples(self):
        folder = ROOT / "examples" / "config"
        done = self.call("--check", "--schema", folder / "schema.AKUTEN", folder / "config.AKUTEN")
        self.assertEqual((done.returncode, done.stdout, done.stderr), (0, "", ""))
        done = self.call("--run", ROOT / "examples" / "documents" / "Groceries.AKUTEN")
        self.assertIn("The full combined price is 7.", done.stdout)

    def test_mistakes(self):
        done = self.call("--json", input="!:=a=1=:!\n!:=b\n")
        self.assertEqual((done.returncode, json.loads(done.stdout)["vars"]), (1, {"a": "1"}))
        self.assertIn("-:2: expected", done.stderr)
        self.assertEqual(self.call("nothing.AKUTEN").returncode, 1)

    def test_versions_agree(self):
        version = re.search(r'^version = "(.+)"', (ROOT / "pyproject.toml").read_text(), re.M)[1]
        self.assertEqual(akuten.load(ROOT / "package.AKUTEN")["vars"]["version"], version)


if __name__ == "__main__":
    if sys.argv[1:] == ["--update"]:
        for case in names():
            (CASES / f"{case}.json").write_text(json.dumps(result(case), ensure_ascii=False, indent=2) + "\n")
    else:
        unittest.main()
