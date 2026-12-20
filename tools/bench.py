#!/usr/bin/env python3
"""Paired Nyathon/Python benchmark runner (standard library only).

For every DIR/<name>.nya that has a DIR/<name>.py, run both RUNS times, check that the
last stdout line of each pair matches, and print a Markdown table of best times.
Exit codes: 0 fine, 1 a program failed or a checksum differs, 2 usage error.
"""
import argparse
import datetime
import os
import shlex
import subprocess
import sys
import time


def run_once(cmd, timeout=None):
    """Run cmd with no stdin; return (seconds, returncode, stdout, stderr).

    A child that runs longer than timeout seconds is killed and reported as returncode 124."""
    start = time.perf_counter()
    try:
        p = subprocess.run(cmd, stdin=subprocess.DEVNULL, capture_output=True,
                           text=True, encoding="utf-8", errors="replace",
                           timeout=timeout)
    except subprocess.TimeoutExpired:
        return float(timeout), 124, "", "timed out after %g s" % timeout
    except OSError as e:
        return 0.0, 127, "", "cannot start %s: %s" % (cmd[0], e)
    return time.perf_counter() - start, p.returncode, p.stdout, p.stderr


def last_line(text):
    lines = text.splitlines()
    return lines[-1].strip() if lines else ""


def bench(name, cmd, runs, timeout=None):
    """Return (best_seconds, checksum, error_text_or_None)."""
    best = None
    check = None
    for _ in range(runs):
        secs, code, out, err = run_once(cmd, timeout)
        if code != 0:
            return None, "", "exit code %d: %s" % (code, err.strip()[:300])
        line = last_line(out)
        if check is not None and line != check:
            return None, "", "checksum differs between runs: %r vs %r" % (check, line)
        check = line
        if best is None or secs < best:
            best = secs
    return best, check or "", None


def main(argv):
    on_win = os.name == "nt"
    ap = argparse.ArgumentParser(prog="bench.py", description=__doc__.split("\n")[0])
    ap.add_argument("--nya", default="build/nyathon.exe" if on_win else "build/nyathon")
    ap.add_argument("--py", default="py -3" if on_win else "python3")
    ap.add_argument("--dir", default="bench")
    ap.add_argument("--only", default=None)
    ap.add_argument("--runs", type=int, default=5)
    ap.add_argument("--timeout", type=float, default=120, metavar="SECONDS")
    ap.add_argument("--nya-args", default="", metavar="ARGS", help="extra arguments for every Nyathon run, e.g. --tree")
    ap.add_argument("--record", default=None, metavar="LABEL")
    try:
        args = ap.parse_args(argv)
    except SystemExit as e:
        return 2 if e.code else 0
    if args.runs < 1 or args.timeout <= 0 or not os.path.isdir(args.dir):
        print("usage error: bad --runs, --timeout or --dir", file=sys.stderr)
        return 2
    names = sorted(f[:-4] for f in os.listdir(args.dir)
                   if f.endswith(".nya") and os.path.exists(os.path.join(args.dir, f[:-4] + ".py")))
    if args.only is not None:
        names = [n for n in names if n == args.only]
    if not names:
        print("usage error: no benchmark pairs found", file=sys.stderr)
        return 2
    py_cmd = shlex.split(args.py)
    # CreateProcess does not find a relative path with a slash on Windows; use an absolute one.
    nya_exe = os.path.abspath(args.nya) if os.path.exists(args.nya) else args.nya
    failed = False
    rows = []
    for name in names:
        base = os.path.join(args.dir, name)
        nya_s, nya_c, nya_e = bench(name, [nya_exe] + shlex.split(args.nya_args) + [base + ".nya"], args.runs, args.timeout)
        py_s, py_c, py_e = bench(name, py_cmd + [base + ".py"], args.runs, args.timeout)
        if nya_e or py_e:
            if nya_e:
                print("FAIL %s: nyathon %s" % (name, nya_e), file=sys.stderr)
            if py_e:
                print("FAIL %s: python %s" % (name, py_e), file=sys.stderr)
            failed = True
            continue
        if nya_c != py_c:
            print("FAIL %s: checksums differ: nyathon %r, python %r" % (name, nya_c, py_c),
                  file=sys.stderr)
            failed = True
            continue
        rows.append((name, nya_s, py_s, nya_s / py_s))
        print("done %s" % name, file=sys.stderr, flush=True)
    lines = ["| benchmark | nyathon s | python s | ratio |", "|---|---|---|---|"]
    for name, n, p, r in rows:
        lines.append("| %s | %.2f | %.2f | %.2f |" % (name, n, p, r))
    if rows:
        worst = max(rows, key=lambda r: r[3])
        lines.append("")
        lines.append("worst ratio: %.2f (%s)" % (worst[3], worst[0]))
    table = "\n".join(lines)
    print(table)
    if args.record and not failed:
        with open(os.path.join(args.dir, "RESULTS.md"), "a", encoding="utf-8", newline="\n") as f:
            f.write("\n## %s %s\n\n%s\n" % (datetime.date.today().isoformat(), args.record, table))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
