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


def names_header(header: str, code: str, names: dict[str, str]) -> bool:
    """Whether `code`, without its comments, includes `header` and names
    something from it: `names[header]`, or else the header's own stem."""
    name = names.get(header, pathlib.PurePosixPath(header).stem)
    return f"<metl/{header}>" in code and re.search(rf"\bmetl::(?:coro::)?{re.escape(name)}\b", code) is not None


def coverage_problems(subjects, covered, excused, uncovered: str) -> list[str]:
    """What is wrong when each of `subjects` must be in exactly one of `covered`
    and `excused`, and nothing else may be excused. `uncovered` ends the message
    about a subject that is in neither."""
    subjects, covered, excused = set(subjects), set(covered), set(excused)
    return (
        [f"{name}: {uncovered}" for name in sorted(subjects - covered - excused)]
        + [f"{name}: covered, so remove its excuse" for name in sorted(subjects & covered & excused)]
        + [f"{name}: excused, but the rule has no such header" for name in sorted(excused - subjects)]
    )


def clean_env(**extra: str) -> dict[str, str]:
    """The environment without GIT_*, plus `extra`. A git hook exports GIT_DIR,
    and with it git in any directory answers about the hook's repository."""
    return {name: value for name, value in os.environ.items() if not name.startswith("GIT_")} | extra


def git(*args: str, cwd: pathlib.Path) -> str:
    """stdout of git in `cwd`; CalledProcessError when it fails."""
    return subprocess.run(["git", *args], cwd=cwd, capture_output=True, text=True, check=True,
                          env=clean_env()).stdout


def tool_file_at(commit: str, name: str, repo: pathlib.Path) -> str:
    """The text of the file `name` under tools/ in `commit`, in whichever folder
    it was: a branch that moves it still has to compare with the old one."""
    paths = git("ls-tree", "-r", "--name-only", commit, "tools/", cwd=repo).splitlines()
    found = [path for path in paths if path.rpartition("/")[2] == name]
    if len(found) != 1:
        raise ValueError(f"{name} is {len(found)} files under tools/ in {commit[:9]}: {found}")
    return git("show", f"{commit}:{found[0]}", cwd=repo)


def release_before(commit: str, repo: pathlib.Path) -> str | None:
    """The newest vX.Y.Z tag reachable from `commit`, or None. Not a tag on `commit`
    itself: release.yml runs the checks on the tagged commit, and compared with
    itself a release passes whatever changed."""

    def ask(*args: str) -> subprocess.CompletedProcess[str]:
        return subprocess.run(["git", *args], cwd=repo, env=clean_env(), capture_output=True, text=True)

    here = ask("tag", "--points-at", f"{commit}^{{commit}}").stdout.split()
    found = ask("describe", "--tags", "--abbrev=0", "--match", "v[0-9]*.[0-9]*.[0-9]*",
                *(f"--exclude={tag}" for tag in here), f"{commit}^{{commit}}")
    return found.stdout.strip() if found.returncode == 0 else None


def outdated_releases(recorded, repo: pathlib.Path) -> list[str]:
    """The releases in `recorded`, a table keyed by the release a check compares
    with, that no check compares with any more. The one before the baseline may
    stay, so that tagging a release does not fail the next run on main."""
    baseline = release_before("HEAD", repo)
    return sorted(set(recorded) - {baseline, baseline and release_before(baseline, repo)})


class ApiError(Exception):
    """A command that asks GitHub failed; the message carries its output."""


def run(command: list[str]) -> str:
    """stdout of `command`, or ApiError naming it with what it printed."""
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode != 0:
        output = (result.stderr or result.stdout).strip() or "no output"
        raise ApiError(f"`{' '.join(command)}` exited {result.returncode}: {output}")
    return result.stdout
