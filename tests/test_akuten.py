"""Run: make check

The files in cases/ are for every reader of AKUTEN: NAME.AKUTEN has to give NAME.json, by the rules of
NAME.schema.AKUTEN if that exists. The wording of errors is free, their file and line are not.
With --update they are written anew. Check the difference then.
"""

import json
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CASES = ROOT / "tests" / "cases"
PROGRAM = os.environ.setdefault("AKUTEN", str(ROOT / "build" / "akuten"))
sys.path.insert(0, str(ROOT / "python"))
import akuten  # noqa: E402


def call(*args, **kwargs):
    return subprocess.run([PROGRAM, *args], capture_output=True, text=True, **kwargs)


def result(name: str) -> dict:
    schema = f"{name}.schema.AKUTEN"
    rules = ["--schema", schema] if (CASES / schema).exists() else []
    return json.loads(call("--json", *rules, f"{name}.AKUTEN", cwd=CASES).stdout)


def names() -> list[str]:
    return sorted(p.stem for p in CASES.glob("*.AKUTEN") if not p.stem.endswith(".schema"))


class Cases(unittest.TestCase):
    def test_cases(self):
        self.assertGreater(len(names()), 8)
        for name in names():
            with self.subTest(name):
                got, want = result(name), json.loads((CASES / f"{name}.json").read_text())
                for data in (got, want):
                    data["errors"] = sorted((e["file"], e["line"]) for e in data["errors"])
                self.assertEqual(got, want)


class Functions(unittest.TestCase):
    TEXT = (
        "!:.sizes=base, it's.:!\n!:=base=20=:!\n!:.dotted.list=a.:!\n!:{ map =\n  key -> it's\n  two -> 2\n}:!\n"
        '!:< size:sh\n  [ "${sizes[1]}" = "it\'s" ] && echo $((base + ${sizes[0]})) "${map[key]}"\n>:!\n'
        "!:< py:python\nimport os\nprint(os.environ['sizes'].split('\\n'), os.environ['map'].split('\\n'))\n>:!\n"
        "!:< broken:sh\n  echo no; exit 1\n>:!\n"
    )

    def test_values(self):
        data = akuten.loads(self.TEXT + "!:=a=$size=:!\n!:=b=$py=:!\n!:=c=$broken=:!\n!:? $size == \"40 it's\"\n!:=d=1=:!\n?:!", run=True)
        self.assertEqual(data["vars"]["a"], "40 it's")
        self.assertEqual(data["vars"]["b"], "['20', \"it's\"] [\"key=it's\", 'two=2']")
        self.assertEqual(data["vars"]["d"], "1")
        self.assertNotIn("c", data["vars"])
        self.assertIn("broken failed", data["errors"][0]["message"])

    def test_nothing_runs_unasked(self):
        with tempfile.TemporaryDirectory() as folder:
            text = f"!:< f:sh\n  touch {folder}/ran\n>:!\n!:=v=$f=:! !:=f=:!\n"
            self.assertEqual(akuten.render(text), "⟨not run⟩ ⟨not run⟩\n")
            self.assertEqual(akuten.loads(text)["errors"][0]["line"], 4)
            akuten.loads(text + "!:? $f\n?:!\n!:=n=!:> g($f) <:!=:!\n")
            akuten.loads(text.replace("!:=v=$f=:!", ""), run=True)  # a reference in prose is only for render
            self.assertEqual(os.listdir(folder), [])
            akuten.render(text, run=True)
            self.assertEqual(os.listdir(folder), ["ran"])

    def test_limits(self):
        for code in ("sleep 30 & sleep 30", "yes"):
            start = time.monotonic()
            data = akuten.loads(f"!:< f:sh\n  {code}\n>:!\n!:=v=$f=:!\n", run=True, timeout=0.5)
            self.assertLess(time.monotonic() - start, 5)
            self.assertEqual(len(data["errors"]), 1)

    def test_interrupt_stops_functions(self):
        with tempfile.TemporaryDirectory() as folder:
            text = f"!:< f:sh\n  echo $$ > {folder}/pid; sleep 30\n>:!\n!:=f=:!\n"
            process = subprocess.Popen([PROGRAM, "--run"], stdin=subprocess.PIPE, stdout=subprocess.DEVNULL)
            process.stdin.write(text.encode())
            process.stdin.close()
            while not (pid := (Path(folder) / "pid").exists() and (Path(folder) / "pid").read_text().strip()):
                time.sleep(0.01)
            process.send_signal(signal.SIGTERM)
            self.assertEqual(process.wait(5), -signal.SIGTERM)
            time.sleep(0.1)
            with self.assertRaises(ProcessLookupError):
                os.kill(int(pid), 0)


class Render(unittest.TestCase):
    TEXT = (
        "# T\r\n;; note\n`!:=x=1=:!` !:=x=1=:! !:=x=:! !:=no=:! $x\n!:.l=x, y.:!\n[!:.l=x, y.:!]\n"
        "!:=l=:! !:=z=$x$x=:!\n!:< k:keys\n  a -> b\n>:!\n```\n!:=x=:!\n```\n!:=open\n"
        "!:@ é in l\n@:!\n!:@ i in l\n- !:$i$:! é !:=x=:!\n!:? $i == y\nlast\n?:!\n@:!\nend !:=x=:!"
    )
    SHOWN = (
        "# T\n;; note\n`!:=x=1=:!` 1 1 Error $x\n[]\n1, y 11\n```\n!:=x=:!\n```\n!:=open\n"
        "!:@ é in l\n@:!\n- 1 é 1\n- y é 1\nlast\nend 1"
    )

    def test_render(self):
        # A name of a loop has to be ASCII, so that loop shows nothing
        shown = self.SHOWN.replace("!:@ é in l\n@:!\n", "")
        self.assertEqual(akuten.render(self.TEXT), shown)

    def test_spans(self):
        text = self.TEXT.replace("\r", "")
        spans = json.loads(call("--spans", input=text).stdout)["spans"]
        for span in reversed(spans):
            text = text[: span["start"]] + span["text"] + text[span["end"] :]
        self.assertEqual(text, akuten.render(self.TEXT))


@unittest.skipUnless(shutil.which("fish") and shutil.which("jq"), "needs fish and jq")
class Fish(unittest.TestCase):
    TEXT = (
        "!:=env.A=$HOME \"q\" \\ it's=:!\n!:.global.b=one, two words.:!\n!:.universal.c=.:!\n!:.shell.unset=GONE.:!\n"
        "!:.shell.path=$HOME/bin.:!\n!:< hi-there:fish\n    echo hi $argv\n>:!\n!:=describe.hi-there=It's me=:!\n"
        "!:< no:sh\n>:!\n!:< a:aliases\n  say -> echo 'a\\b'\n>:!\n!:< k:keys.insert\n  ctrl-w -> -m default repaint\n>:!\n"
        "!:? $interactive\n!:=global.d=1=:!\n?:!\n!:< s:startup\nhi-there $b[2]\n>:!\n"
    )

    def test_config(self):
        with tempfile.TemporaryDirectory() as folder:
            home = Path(folder)
            (home / "bin").mkdir()
            (home / "akuten").symlink_to(PROGRAM)
            (home / "c.AKUTEN").write_text(self.TEXT)
            code = (
                f"source {ROOT}/fish/akuten.fish {home}/c.AKUTEN; echo $A; count $b; set -q c; and count $c; set -q GONE; or echo gone;"
                "set -q d; or echo script; contains ~/bin $fish_user_paths; and echo path; say; functions -Dv hi-there | tail -n 1;"
                "fish_user_key_bindings; bind -M insert ctrl-w"
            )
            env = {"PATH": f"{home}:{os.environ['PATH']}", "HOME": folder, "GONE": "1"}
            done = subprocess.run(["fish", "--no-config", "-c", code], env=env, capture_output=True, text=True)
            self.assertEqual(
                done.stdout.splitlines(),
                ["hi two words", f"{folder} \"q\" \\ it's", "2", "0", "gone", "script", "path", "a\\b", "It's me",
                 "bind -M insert -m default ctrl-w repaint"],
            )
            self.assertIn("no is written in sh", done.stderr)


class SchemaMistakes(unittest.TestCase):
    def test_mistakes(self):
        lines = ("a -> intger", "a -> integer, min=x", "a -> integer, max=1, default=2", "a -> text, min=1", "a -> text, requird",
                 "a.* -> text, default=1", "a -> text, required, default=1", "a b -> text", "include -> text", "a -> x|")
        with tempfile.TemporaryDirectory() as folder:
            schema = Path(folder) / "schema.AKUTEN"
            for text in [f"!:< o:options\n{line}\n>:!\n" for line in lines] + ["!:< k:kinds\n  a -> table\n>:!\n"]:
                schema.write_text(text)
                with self.subTest(text), self.assertRaisesRegex(akuten.AkutenError, r"schema.AKUTEN:2: "):
                    akuten.loads("", schema)
            schema.write_text("!:< k:optoins\n  a -> text\n>:!\n")
            with self.assertRaises(akuten.AkutenError):
                akuten.loads("", schema)


class Limits(unittest.TestCase):
    def test_too_much(self):
        loops = "!:.l=1,2,3,4,5,6,7,8,9,10.:!\n" + "!:@ a in l\n" * 12 + "@:!\n" * 12
        doubling = "!:( f(a)\n!:> f(!:$a$:!!:$a$:!) <:!\n):!\n!:> f(xxxxxxxx) <:!\n"
        nested = "!:? 1\n" * 5000
        for text in (loops, doubling, nested):
            start = time.monotonic()
            self.assertTrue(akuten.loads(text)["errors"])
            self.assertLess(time.monotonic() - start, 10)


class CommandLine(unittest.TestCase):
    def test_examples(self):
        folder = ROOT / "examples" / "config"
        done = call("--check", "--schema", folder / "schema.AKUTEN", folder / "config.AKUTEN")
        self.assertEqual((done.returncode, done.stdout, done.stderr), (0, "", ""))
        done = call("--run", ROOT / "examples" / "documents" / "Groceries.AKUTEN")
        self.assertIn("The full combined price is 7.", done.stdout)

    def test_mistakes(self):
        done = call("--json", input="!:=a=1=:!\n!:=b\n")
        self.assertEqual((done.returncode, json.loads(done.stdout)["vars"]), (1, {"a": "1"}))
        self.assertIn("-:2: expected", done.stderr)
        self.assertEqual(call("nothing.AKUTEN").returncode, 1)
        self.assertEqual(call(ROOT).returncode, 1)
        with self.assertRaises(akuten.AkutenError):
            akuten.load("nothing.AKUTEN")

    def test_versions_agree(self):
        version = call("--version").stdout.split()[1]
        self.assertEqual(akuten.load(ROOT / "package.AKUTEN")["vars"]["version"], version)
        for file in ("python/pyproject.toml", "editors/vscode/package.json"):
            self.assertRegex((ROOT / file).read_text(), rf'"?version"?\s*[=:]\s*"{re.escape(version)}"')


class Editors(unittest.TestCase):
    """All themes use the colors of editors/palette.AKUTEN, which have to be readable on its background."""

    def test_colors(self):
        color = akuten.load(ROOT / "editors" / "palette.AKUTEN")["maps"]["color"]
        for file in ("emacs/akuma-theme.el", "vim/colors/akuma.vim", "vscode/themes/akuma-color-theme.json", "kate/akuma.theme",
                     "sublime/Akuma.tmTheme", "gtksourceview/akuma.xml", "kitty/akuma.conf"):
            with self.subTest(file):
                used = set(re.findall(r"#[0-9a-fA-F]{6}\b", (ROOT / "editors" / file).read_text()))
                self.assertGreater(len(used), 10)
                self.assertLessEqual({c.lower() for c in used}, set(color.values()))

        def light(value: str) -> float:
            parts = [int(value[i : i + 2], 16) / 255 for i in (1, 3, 5)]
            r, g, b = (p / 12.92 if p <= 0.04045 else ((p + 0.055) / 1.055) ** 2.4 for p in parts)
            return 0.2126 * r + 0.7152 * g + 0.0722 * b

        for name in set(color) - {"background", "surface", "border", "crimson"}:
            for behind in ("background", "surface"):
                self.assertGreater((light(color[name]) + 0.05) / (light(color[behind]) + 0.05), 4.5, f"{name} on {behind}")


if __name__ == "__main__":
    if sys.argv[1:] == ["--update"]:
        for case in names():
            (CASES / f"{case}.json").write_text(json.dumps(result(case), ensure_ascii=False, indent=2) + "\n")
    else:
        unittest.main()
