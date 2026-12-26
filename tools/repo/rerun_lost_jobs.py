#!/usr/bin/env python3
"""Rerun a failed workflow run whose jobs only lacked a runner.

GitHub drops a job it finds no runner for after about 15 minutes: the job ends
`cancelled` without a single step, the run fails, and nothing of METL was
tested. Seven nightlies failed that way between 2026-12-15 and 2026-12-24
(#800), and pull requests were rerun by hand up to five times.

A run is rerun (its failed jobs only) when every job that failed was dropped
like that. One job that ran and failed is a result: the run is left alone.
`ci-gate` and `main-gate` do not count, they repeat what the others said.

This stays until the rerun ends and judges it again, up to MAX_ATTEMPTS.
GitHub starts no workflow for most events its own token causes, and does not
document whether a rerun's completion is one of them, so nothing here waits
for a second event: a nightly's last failure would go unreported.

Writes `failed=<true|false>` to $GITHUB_OUTPUT: whether the run still failed
at the end.

Usage (failed-runs.yml, with GH_TOKEN set and `actions: write`, `checks: read`,
`pull-requests: read`):
    tools/repo/rerun_lost_jobs.py --repo owner/name --run-id 123 [--dry-run]
    tools/repo/rerun_lost_jobs.py --self-test
"""

import argparse
import contextlib
import io
import json
import os
import pathlib
import sys
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "common"))
from common import ApiError, run

# The first run included. The runs rerun by hand on 2026-12-24 needed up to 6.
MAX_ATTEMPTS = 6
POLL_SECONDS = 60
# Consecutive minutes the API may fail before this gives up.
API_FAILURES = 10
# GitHub gives up on a page of jobs after about 10 seconds. For a run of 91 jobs,
# 100 a page was a 502 every time, and 30 a page took 5 seconds (2026-12-26).
JOBS_PER_PAGE = 30
FAN_IN = ("ci-gate", "main-gate")
NO_RUNNER = "was not acquired by Runner"
PASSED = ("success", "skipped", "neutral")


def failed_jobs(jobs):
    """The jobs that did not pass, without the fan-in jobs. A job of a called
    workflow is named `<caller> / <job>`."""
    return [job for job in jobs
            if job["conclusion"] not in PASSED and job["name"].rpartition(" / ")[2] not in FAN_IN]


def lost(job):
    """Whether GitHub dropped the job for want of a runner. A job cancelled by a
    newer push may have no steps either; only the annotation tells them apart."""
    return not job["steps"] and any(NO_RUNNER in message for message in job["annotations"])


def verdict(attempt, conclusion, jobs, superseded):
    """('passed' | 'rerun' | 'stop', why) for a completed run."""
    if conclusion in PASSED:
        return "passed", f"attempt {attempt} ended in {conclusion}"
    failed = failed_jobs(jobs)
    ran = [job["name"] for job in failed if not lost(job)]
    if ran:
        return "stop", f"not for want of a runner: {', '.join(ran)}"
    if not failed:
        return "stop", f"the run ended in {conclusion} with no failed job"
    names = ", ".join(job["name"] for job in failed)
    if superseded:
        return "stop", f"no runner for {names}, but the pull request moved on or closed"
    if attempt >= MAX_ATTEMPTS:
        return "stop", f"no runner for {names} in {attempt} attempts"
    return "rerun", f"no runner for {names}"


def api(path, *args):
    return run(["gh", "api", path, *args])


def fetch_jobs(repo, run_id):
    """The latest attempt's jobs; annotations only for those that could be lost."""
    out = api(f"repos/{repo}/actions/runs/{run_id}/jobs?per_page={JOBS_PER_PAGE}", "--paginate",
              "--jq", ".jobs[] | {id, name, conclusion, steps: (.steps | length)} | tojson")
    jobs = [json.loads(line) for line in out.splitlines()]
    for job in jobs:
        job["annotations"] = []
    for job in failed_jobs(jobs):
        if not job["steps"]:
            job["annotations"] = [note["message"] or "" for note in
                                  json.loads(api(f"repos/{repo}/check-runs/{job['id']}/annotations"))]
    return jobs


def is_superseded(repo, state):
    """Whether a pull request's run no longer tests its head. Rerunning it would
    cancel the newer run, which shares its concurrency group."""
    if state["event"] != "pull_request":
        return False
    owner = (state.get("head_repository") or {}).get("owner", {}).get("login")
    if owner is None:  # the fork is gone
        return True
    pulls = json.loads(api(f"repos/{repo}/pulls", "--method", "GET", "-f", "state=open",
                           "-f", f"head={owner}:{state['head_branch']}"))
    return all(pull["head"]["sha"] != state["head_sha"] for pull in pulls)


def patiently(call, pause=time.sleep):
    """`call()`, again after a pause while GitHub's API fails."""
    for left in range(API_FAILURES - 1, -1, -1):
        try:
            return call()
        except ApiError as error:
            if left == 0:
                raise
            print(f"{error}; trying again", flush=True)
            pause(POLL_SECONDS)


def completed(repo, run_id, attempt, pause=time.sleep):
    """The run once attempt `attempt` or a later one is complete."""
    while True:
        state = patiently(lambda: json.loads(api(f"repos/{repo}/actions/runs/{run_id}")), pause)
        if state["status"] == "completed" and state["run_attempt"] >= attempt:
            return state
        pause(POLL_SECONDS)


def follow(repo, run_id, dry_run=False, pause=time.sleep):
    """Judges and reruns until the run passes or a rerun cannot help. True if it passed."""
    attempt = 1
    while True:
        state = completed(repo, run_id, attempt, pause)
        attempt = state["run_attempt"]
        jobs = [] if state["conclusion"] in PASSED else patiently(lambda: fetch_jobs(repo, run_id), pause)
        superseded = patiently(lambda: is_superseded(repo, state), pause)
        what, why = verdict(attempt, state["conclusion"], jobs, superseded)
        print(f"attempt {attempt}: {what}: {why}", flush=True)
        if what != "rerun" or dry_run:
            return what == "passed"
        # Not repeated blindly: a request that failed may have been accepted.
        api(f"repos/{repo}/actions/runs/{run_id}/rerun-failed-jobs", "--method", "POST")
        attempt += 1


def self_test():
    failures = []

    def job(name, conclusion="success", steps=5, annotations=()):
        return {"id": 1, "name": name, "conclusion": conclusion, "steps": steps, "annotations": list(annotations)}

    note = "The job was not acquired by Runner of type hosted even after multiple attempts"
    dropped = job("host-test / macos-26 / clang / Debug", "cancelled", 0, [note])
    gate = job("ci-gate", "failure")
    red = job("sanitizers", "failure")
    fine = job("host-test / ubuntu")
    cases = [
        ("a dropped job", 1, "failure", [fine, dropped, gate], False, "rerun"),
        ("a dropped job under main.yml", 1, "failure", [dropped, job("full / ci-gate", "failure"),
                                                          job("main-gate", "failure")], False, "rerun"),
        ("a job that ran and failed", 1, "failure", [red, gate], False, "stop"),
        ("a dropped job beside a real failure", 1, "failure", [dropped, red, gate], False, "stop"),
        ("a job cancelled by a newer push", 1, "cancelled", [job("lto", "cancelled", 0)], False, "stop"),
        ("a job that timed out", 1, "failure", [job("lto", "cancelled", 4, [note])], False, "stop"),
        ("only the gate failed", 1, "failure", [fine, gate], False, "stop"),
        ("a pull request that moved on", 1, "failure", [dropped, gate], True, "stop"),
        ("the last attempt but one", MAX_ATTEMPTS - 1, "failure", [dropped, gate], False, "rerun"),
        ("the last attempt", MAX_ATTEMPTS, "failure", [dropped, gate], False, "stop"),
        ("a rerun that passed", 2, "success", [], False, "passed"),
    ]
    for what, attempt, conclusion, jobs, superseded, want in cases:
        got = verdict(attempt, conclusion, jobs, superseded)
        if got[0] != want:
            failures.append(f"{what}: {got}, want {want}")

    # follow() against a run whose attempts end as listed; `posts` counts the reruns.
    def play(ends, api_errors=0):
        now = {"attempt": 1, "polls": 0, "posts": 0, "errors": api_errors}

        def fake(path, *args):
            if now["errors"]:
                now["errors"] -= 1
                raise ApiError("HTTP 502")
            if path.endswith("/rerun-failed-jobs"):
                now.update(attempt=now["attempt"] + 1, posts=now["posts"] + 1, polls=0)
                return ""
            if "/jobs?" in path:
                return "\n".join(json.dumps(entry) for entry in ends[now["attempt"] - 1])
            if path.endswith("/annotations"):
                return json.dumps([{"message": note}])
            now["polls"] += 1
            # The first answer after a rerun is still the finished attempt before it.
            stale = now["attempt"] > 1 and now["polls"] == 1
            shown = now["attempt"] - stale
            running = not stale and now["polls"] == 2 and now["attempt"] > 1
            return json.dumps({"event": "schedule", "run_attempt": shown,
                               "status": "in_progress" if running else "completed",
                               "conclusion": None if running else "failure" if ends[shown - 1] else "success"})

        real = globals()["api"]
        globals()["api"] = fake
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                return follow("o/r", 1, pause=lambda _: None), now["posts"]
        finally:
            globals()["api"] = real

    for what, got, want in (
            ("dropped twice, then passed", play([[dropped], [dropped], []]), (True, 2)),
            ("dropped, then a real failure", play([[dropped], [red]]), (False, 1)),
            ("dropped every time", play([[dropped]] * MAX_ATTEMPTS), (False, MAX_ATTEMPTS - 1)),
            ("a passing API glitch", play([[dropped], []], api_errors=3), (True, 1))):
        if got != want:
            failures.append(f"{what}: (passed, reruns) = {got}, want {want}")
    try:
        play([[dropped], []], api_errors=API_FAILURES)
        failures.append("an API that never answers was not an error")
    except ApiError:
        pass

    for failure in failures:
        print(f"::error::self-test: {failure}")
    if failures:
        return 1
    print("rerun_lost_jobs self-test passed: only runs whose every failure lacked a runner are rerun, "
          "up to the limit, and the last outcome is the one reported")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    parser.add_argument("--repo")
    parser.add_argument("--run-id", type=int)
    parser.add_argument("--dry-run", action="store_true", help="judge the run, rerun nothing")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        return self_test()
    if not args.repo or not args.run_id:
        parser.error("--repo and --run-id are required")
    passed = follow(args.repo, args.run_id, args.dry_run)
    output = os.environ.get("GITHUB_OUTPUT")
    if output:
        with open(output, "a", encoding="utf-8") as handle:
            handle.write(f"failed={'false' if passed else 'true'}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
