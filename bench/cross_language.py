#!/usr/bin/env python3
"""Run comparable cross-language fixtures using only the Python standard library."""
import argparse
import os
from pathlib import Path
import signal
import shutil
import statistics
import subprocess
import tempfile
import time

FIXTURES = Path(__file__).resolve().parent / "workloads"
WORKLOADS = ("integer_sum", "dot_product")


def run_measured(command, env=None, cwd=None, timeout=120):
    """Fork a process with isolated output, wait4 metrics, and a hard timeout."""
    environment = os.environ.copy() if env is None else env
    with tempfile.TemporaryFile() as stdout, tempfile.TemporaryFile() as stderr:
        start = time.perf_counter_ns()
        pid = os.fork()
        if pid == 0:
            try:
                os.setpgid(0, 0)
                os.dup2(stdout.fileno(), 1)
                os.dup2(stderr.fileno(), 2)
                if cwd:
                    os.chdir(cwd)
                os.execvpe(str(command[0]), [str(x) for x in command], environment)
            except BaseException as exc:
                os.write(2, (str(exc) + "\n").encode(errors="replace"))
                os._exit(127)
        deadline = time.monotonic() + timeout
        while True:
            got, status, usage = os.wait4(pid, os.WNOHANG)
            if got:
                break
            if time.monotonic() >= deadline:
                try:
                    os.killpg(pid, signal.SIGTERM)
                except ProcessLookupError:
                    pass
                grace = time.monotonic() + 1
                while time.monotonic() < grace:
                    got, status, usage = os.wait4(pid, os.WNOHANG)
                    if got:
                        break
                    time.sleep(.02)
                else:
                    try:
                        os.killpg(pid, signal.SIGKILL)
                    except ProcessLookupError:
                        pass
                    _, status, usage = os.wait4(pid, 0)
                elapsed = (time.perf_counter_ns() - start) / 1_000_000
                stdout.seek(0); out = stdout.read()
                stderr.seek(0); err = stderr.read()
                return None, out, err, metrics(usage, elapsed), f"timeout >{timeout}s"
            time.sleep(.005)
        elapsed = (time.perf_counter_ns() - start) / 1_000_000
        stdout.seek(0); out = stdout.read()
        stderr.seek(0); err = stderr.read()
    rc = os.waitstatus_to_exitcode(status)
    return rc, out, err, metrics(usage, elapsed), None


def metrics(usage, elapsed):
    rss_bytes = usage.ru_maxrss if os.uname().sysname == "Darwin" else usage.ru_maxrss * 1024
    return {"wall_ms": elapsed, "user_ms": usage.ru_utime * 1000,
            "sys_ms": usage.ru_stime * 1000, "rss_kib": rss_bytes / 1024,
            "cpu_pct": 100 * (usage.ru_utime + usage.ru_stime) / max(elapsed / 1000, 1e-9)}


def diagnostic(rc, out, err, timed_out):
    if timed_out:
        reason = timed_out
    elif rc:
        lines = (err.decode(errors="replace") + "\n" + out.decode(errors="replace")).splitlines()
        reason = " | ".join(lines[-5:]) if lines else "no diagnostic output"
        reason = f"exit {rc}: {reason}"
    elif out:
        reason = f"unexpected stdout {out[:120]!r}"
    elif err:
        reason = f"unexpected stderr {err[:120]!r}"
    else:
        reason = "incorrect output"
    return " ".join(reason.replace("\x00", "?").split())[:300]


def require_success(command, env=None, cwd=None, allow_stdout=False, allow_stderr=False):
    rc, out, err, measured, timeout = run_measured(command, env, cwd)
    if rc != 0 or (out and not allow_stdout) or (err and not allow_stderr) or timeout:
        raise RuntimeError(diagnostic(rc, out, err, timeout))
    return measured


def median_metrics(samples):
    return {key: statistics.median(m[key] for m in samples) for key in samples[0]}


def combined_metrics(samples):
    wall = sum(m["wall_ms"] for m in samples)
    user, system = sum(m["user_ms"] for m in samples), sum(m["sys_ms"] for m in samples)
    return {"wall_ms": wall, "user_ms": user, "sys_ms": system,
            "rss_kib": max(m["rss_kib"] for m in samples),
            "cpu_pct": 100 * (user + system) / max(wall, 1e-9)}


def fmt(m):
    return (f"elapsed {m['wall_ms']:.3f} ms; user {m['user_ms']:.3f} ms; "
            f"system {m['sys_ms']:.3f} ms; CPU {m['cpu_pct']:.1f}%; peak RSS {m['rss_kib']:.0f} KiB")


def tool(path):
    found = shutil.which(path) or path
    return str(Path(found).resolve())


def version(path, arg="--version"):
    try:
        result = subprocess.run([path, arg], text=True, capture_output=True, timeout=10)
        return (result.stdout or result.stderr).splitlines()[0]
    except Exception as exc:
        return f"unavailable ({exc})"


def warn(workload, target, phase, detail, attempt, total):
    print(f"WARNING workload={workload} target={target} phase={phase} status={detail} attempt={attempt}/{total}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler")
    parser.add_argument("--cc", default="clang")
    parser.add_argument("--gcc", default="gcc")
    parser.add_argument("--rustc", default="rustc")
    parser.add_argument("--lean", default="lean")
    parser.add_argument("--leanc", default="leanc")
    parser.add_argument("--goose", default="goose")
    parser.add_argument("--blood", default="blood")
    parser.add_argument("--blood-std-store")
    parser.add_argument("--runs", type=int, default=9)
    args = parser.parse_args()
    if not 3 <= args.runs <= 101 or args.runs % 2 == 0:
        parser.error("--runs must be an odd number from 3 to 101")
    compiler, cc, gcc, rustc = map(tool, (args.compiler, args.cc, args.gcc, args.rustc))
    lean, leanc, goose, blood = map(tool, (args.lean, args.leanc, args.goose, args.blood))
    gcc_label = version(gcc)
    if "clang version" in gcc_label.lower():
        print(f"WARNING target=GCC phase=identity status=selected compiler is Clang ({gcc_label}); GCC rows will be omitted")
        gcc = None
    repo = Path(__file__).resolve().parents[1]
    print("toolchains:")
    for label, path in (("Zov", compiler), ("Clang", cc), ("GCC", gcc or args.gcc), ("Rust", rustc),
                        ("Lean", lean), ("Goose", goose), ("Blood", blood)):
        print(f"  {label}: {version(path, 'version' if label == 'Goose' else '--version')} [{path}]")

    with tempfile.TemporaryDirectory(prefix="zov-cross-bench-", dir=repo / "bench") as temp, \
            tempfile.TemporaryDirectory(prefix="zov-blood-cache-") as blood_cache_folder:
        root = Path(temp)
        print(f"repetitions: {args.runs}; workload iterations: 2,000,000 each")
        for workload in WORKLOADS:
            zov, rawc = FIXTURES / f"{workload}.zov", FIXTURES / f"{workload}.c"
            rs, lean_src = FIXTURES / "rust" / f"{workload}.rs", FIXTURES / f"{workload}.lean"
            goose_src, blood_src = FIXTURES / f"{workload}.goose", FIXTURES / f"{workload}.blood"
            folder = root / workload; folder.mkdir()
            print(f"\n## {workload}")
            build, binaries = {}, {}

            def build_target(label, maker, env=None, cwd=None, allow_stdout=False, allow_stderr=False):
                measures, binary = [], folder / ("bin-" + str(len(build)))
                for rep in range(1, args.runs + 1):
                    try:
                        run_env = env(rep) if callable(env) else env
                        measures.append(require_success(maker(binary), run_env, cwd, allow_stdout, allow_stderr))
                    except Exception as exc:
                        warn(workload, label, "build", str(exc), rep, args.runs)
                        return
                build[label] = (median_metrics(measures), binary.stat().st_size)
                binaries[label] = binary

            build_target("Zov C99 / embedded TinyCC",
                         lambda b: [compiler, zov, "-o", b],
                         dict(os.environ, ZOV_CC="/benchmark-must-not-fallback"))
            emitted = folder / "zov-emitted.c"
            emission = []
            for rep in range(1, args.runs + 1):
                rc, out, err, metric, timeout = run_measured([compiler, "--emit-c", zov])
                if rc != 0 or timeout:
                    warn(workload, "Zov C source emission", "build", diagnostic(rc, out, err, timeout), rep, args.runs)
                    emission = []; break
                emission.append(metric); emitted.write_bytes(out)
            if emission:
                build["Zov C source emission"] = (median_metrics(emission), emitted.stat().st_size)
                for label, ccpath in (("Zov emitted C / Clang", cc), ("Zov emitted C / GCC", gcc)):
                    if ccpath is None:
                        warn(workload, label, "availability", "selected compiler is not genuine GCC", 0, 0)
                        continue
                    build_target(label, lambda b, cp=ccpath: [cp, "-O3", "-std=c99", emitted, "-o", b])
            # Native compilation is attempted on every repetition and is always nonfatal.
            native_measures, native_binary = [], folder / ("bin-" + str(len(build)))
            for rep in range(1, args.runs + 1):
                rc, out, err, measured, timeout = run_measured(
                    [compiler, "--backend=native", "--native-opt=1", zov, "-o", native_binary])
                if rc != 0 or err or timeout:
                    warn(workload, "Zov native O1", "build", diagnostic(rc, out, err, timeout), rep, args.runs)
                else:
                    native_measures.append(measured)
            if len(native_measures) == args.runs:
                build["Zov native O1"] = (median_metrics(native_measures), native_binary.stat().st_size)
                binaries["Zov native O1"] = native_binary
            for label, cp in (("Handwritten C99 / Clang", cc), ("Handwritten C99 / GCC", gcc)):
                if cp is None:
                    warn(workload, label, "availability", "selected compiler is not genuine GCC", 0, 0)
                    continue
                build_target(label, lambda b, cp=cp: [cp, "-O3", "-std=c99", rawc, "-o", b])
            build_target("Rust", lambda b: [rustc, "-O", rs, "-o", b])

            proof = []
            for rep in range(1, args.runs + 1):
                try: proof.append(require_success([lean, lean_src]))
                except Exception as exc:
                    warn(workload, "Lean proof/elaboration", "build", str(exc), rep, args.runs); proof = []; break
            if proof:
                build["Lean proof/elaboration (separate)"] = (median_metrics(proof), lean_src.stat().st_size)
                lean_bin, generated = folder / ("bin-" + str(len(build))), folder / "lean-generated.c"
                measures = []
                for rep in range(1, args.runs + 1):
                    try:
                        codegen = require_success([lean, "-c", generated, lean_src])
                        compile_metric = require_success([leanc, "-O3", "-o", lean_bin, generated])
                        measures.append(combined_metrics([codegen, compile_metric]))
                    except Exception as exc:
                        warn(workload, "Lean generated C / leanc", "build", str(exc), rep, args.runs); measures = []; break
                if measures:
                    build["Lean generated C / leanc"] = (median_metrics(measures), lean_bin.stat().st_size)
                    binaries["Lean generated C / leanc"] = lean_bin

            for label, source in (("Goose / Clang", goose_src),):
                binary, measures = folder / ("bin-" + str(len(build))), []
                for rep in range(1, args.runs + 1):
                    home = folder / f"goose-home-{rep}"; home.mkdir()
                    try: measures.append(require_success([goose, "build", "-O2", "--standalone", "--cc", cc, "-o", binary, source], dict(os.environ, GOOSE_HOME=str(home)), allow_stdout=True))
                    except Exception as exc:
                        warn(workload, label, "build", str(exc), rep, args.runs); measures = []; break
                if measures:
                    build[label] = (median_metrics(measures), binary.stat().st_size); binaries[label] = binary

            if Path(blood).is_file():
                project = folder / "blood-project"; project.mkdir()
                (project / "package.blood").write_text(f'Package {{\n    name: "{workload}"\n    entry: "{workload}.main"\n}}\n')
                shutil.copyfile(blood_src, project / f"{workload}.blood")
                std_store = args.blood_std_store or str(Path(blood).parent / "std-store")
                def blood_env(rep):
                    return dict(os.environ, BLOOD_STD_STORE=std_store,
                                BLOOD_PKG_CACHE=str(Path(blood_cache_folder) / f"pkg-cache-{workload}-{rep}"),
                                XDG_CACHE_HOME=str(Path(blood_cache_folder) / f"cache-{workload}-{rep}"))
                check_rc, check_out, check_err, _, check_timeout = run_measured(
                    [blood, "--all-errors", "check"], blood_env(0), str(project))
                if check_rc != 0 or check_timeout:
                    warn(workload, "Blood / Clang", "check", diagnostic(check_rc, check_out, check_err, check_timeout), 1, 1)
                else:
                    build_target("Blood / Clang", lambda b: [blood, "--all-errors", "build", f"{workload}.main", "--release", "-o", b], blood_env, str(project), allow_stdout=True)
            else:
                warn(workload, "Blood / Clang", "availability", "toolchain unavailable locally; Linux Actions target is pinned", 0, 0)

            samples = {name: [] for name in binaries}
            names = list(binaries)
            for run in range(args.runs):
                rotated = names[run % len(names):] + names[:run % len(names)] if names else []
                for name in rotated:
                    if name not in binaries:
                        continue
                    rc, out, err, measured, timeout = run_measured([binaries[name]])
                    if rc != 0 or out or err or timeout:
                        warn(workload, name, "run", diagnostic(rc, out, err, timeout), run + 1, args.runs)
                        samples[name] = []; binaries.pop(name, None)
                    elif samples.get(name) is not None:
                        samples[name].append(measured)
            print("| Target | Build median | Run median | Binary bytes |")
            print("| --- | --- | --- | ---: |")
            for name, build_metrics in build.items():
                run_samples = samples.get(name, [])
                if name in binaries and len(run_samples) == args.runs:
                    print(f"| {name} | {fmt(build_metrics[0])} | {fmt(median_metrics(run_samples))} | {build_metrics[1]} |")
                elif name in binaries:
                    print(f"| {name} | {fmt(build_metrics[0])} | omitted after run failure | {build_metrics[1]} |")
                else:
                    print(f"| {name} | {fmt(build_metrics[0])} | not an executable run | {build_metrics[1]} |")
            print("Artifacts at workload peak: " + str(sum(p.stat().st_size for p in folder.rglob("*") if p.is_file())) + " B")


if __name__ == "__main__":
    main()
