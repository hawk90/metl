"""Helpers that several checkers in tools/ share. Not a checker itself."""

import os
import pathlib
import re
import subprocess

# A string or character literal, kept, or a comment, removed. A line comment
# runs on through a backslash-newline, as the compiler reads it, and a `/*`
# inside a string starts nothing (#614). Raw string literals are not recognised:
# the headers and the probes have none.
_TOKEN = re.compile(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|//(?:\\\n|[^\n])*|/\*.*?\*/', re.S)


def strip_comments(text: str) -> str:
    """`text` with every comment replaced by a space; string literals kept."""
    return _TOKEN.sub(lambda m: " " if m.group(0)[0] == "/" else m.group(0), text)


def strip_line_comment(line: str) -> str:
    """The part of one line before `//`. A `//` inside a string counts too."""
    return line.partition("//")[0]


def public_headers(root: pathlib.Path) -> list[str]:
    """The headers under include/metl/ outside detail/ and exp/, relative to it."""
    include = root / "include" / "metl"
    return sorted(
        path.relative_to(include).as_posix()
        for path in include.rglob("*.hpp")
        if path.relative_to(include).parts[0] not in ("detail", "exp")
    )


def clean_env(**extra: str) -> dict[str, str]:
    """The environment without GIT_*, plus `extra`. A git hook exports GIT_DIR,
    and with it git in any directory answers about the hook's repository."""
    return {name: value for name, value in os.environ.items() if not name.startswith("GIT_")} | extra


class ApiError(Exception):
    """A command that asks GitHub failed; the message carries its output."""


def run(command: list[str]) -> str:
    """stdout of `command`, or ApiError naming it with what it printed."""
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode != 0:
        output = (result.stderr or result.stdout).strip() or "no output"
        raise ApiError(f"`{' '.join(command)}` exited {result.returncode}: {output}")
    return result.stdout
