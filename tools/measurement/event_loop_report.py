"""Turn desktop event-loop measurement samples into a contract result document.

The desktop app's ``AUS_MEASURE`` mode writes raw samples as JSON lines: a
``meta`` line with the workload parameters, then one ``sample`` line per raw
value. This tool reads those lines, computes the statistics the
``desktop.event-loop`` method declares, and emits a result document that
``validate.py`` can cross-check against the method.

Build and source provenance the app cannot know (preset, compiler, commit) and
the host environment are supplied here: the environment is auto-detected on the
host and every field can be overridden on the command line so before/after
runs on the same machine stay comparable.

Usage::

    python -m tools.measurement.event_loop_report \
        --samples aus-event-loop-measurements.jsonl \
        --method contracts/measurement/methods/desktop-event-loop.json \
        --preset desktop-release-x64 --configuration release \
        --compiler-name clang++ --compiler-version 18.1.8 \
        --commit <sha> --runner-class local \
        --out result.json
"""

from __future__ import annotations

import argparse
import json
import os
import platform
import subprocess
import sys
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

from tools.measurement import validate

ROOT = validate.REPOSITORY_ROOT
DEFAULT_METHOD = (
    ROOT / "contracts" / "measurement" / "methods" / "desktop-event-loop.json"
)

# Metric ids the app emits; kept in sync with the method document.
METRIC_IDS = ("idle_cpu", "wakeups", "input_frame_latency")


def read_samples(path: Path) -> tuple[dict[str, Any], dict[str, list[float]]]:
    """Parse the JSON lines into (meta, {metric: [values]})."""
    meta: dict[str, Any] = {}
    samples: dict[str, list[float]] = {metric: [] for metric in METRIC_IDS}
    for raw_line in path.read_text(encoding="utf-8").splitlines():
        line = raw_line.strip()
        if not line:
            continue
        record = json.loads(line)
        kind = record.get("record")
        if kind == "meta":
            meta = record
        elif kind == "sample":
            metric = record.get("metric")
            if metric in samples:
                samples[metric].append(float(record["value"]))
    return meta, samples


def _detect_cpu_model() -> str:
    if platform.system() == "Windows":
        try:
            import winreg

            key = winreg.OpenKey(
                winreg.HKEY_LOCAL_MACHINE,
                r"HARDWARE\DESCRIPTION\System\CentralProcessor\0",
            )
            value, _ = winreg.QueryValueEx(key, "ProcessorNameString")
            text = str(value).strip()
            if text:
                return text
        except OSError:
            pass
    return platform.processor() or "unknown-cpu"


def _detect_memory_bytes() -> int:
    if platform.system() == "Windows":
        try:
            import ctypes

            class MemoryStatusEx(ctypes.Structure):
                _fields_ = [
                    ("dwLength", ctypes.c_ulong),
                    ("dwMemoryLoad", ctypes.c_ulong),
                    ("ullTotalPhys", ctypes.c_ulonglong),
                    ("ullAvailPhys", ctypes.c_ulonglong),
                    ("ullTotalPageFile", ctypes.c_ulonglong),
                    ("ullAvailPageFile", ctypes.c_ulonglong),
                    ("ullTotalVirtual", ctypes.c_ulonglong),
                    ("ullAvailVirtual", ctypes.c_ulonglong),
                    ("ullAvailExtendedVirtual", ctypes.c_ulonglong),
                ]

            status = MemoryStatusEx()
            status.dwLength = ctypes.sizeof(MemoryStatusEx)
            if ctypes.windll.kernel32.GlobalMemoryStatusEx(
                ctypes.byref(status)
            ):
                return int(status.ullTotalPhys)
        except (OSError, AttributeError):
            pass
    return 0


def detect_environment(overrides: dict[str, Any]) -> dict[str, Any]:
    """Build the environment block, auto-detecting the host where possible."""
    memory_bytes = overrides.get("memory_bytes")
    if memory_bytes is None:
        memory_bytes = _detect_memory_bytes()
    environment: dict[str, Any] = {
        "os": overrides.get("os") or platform.system().lower(),
        "os_version": overrides.get("os_version")
        or platform.version()
        or platform.release(),
        "architecture": overrides.get("architecture")
        or platform.machine().lower(),
        "cpu_model": overrides.get("cpu_model") or _detect_cpu_model(),
        "logical_cpus": overrides.get("logical_cpus") or (os.cpu_count() or 1),
        "memory_bytes": int(memory_bytes),
        "runner_class": overrides.get("runner_class") or "local",
    }
    if environment["memory_bytes"] < 1:
        raise SystemExit(
            "could not detect total memory; pass --memory-bytes explicitly"
        )
    return environment


def _git_output(args: list[str]) -> str | None:
    try:
        completed = subprocess.run(
            ["git", *args],
            capture_output=True,
            text=True,
            check=True,
            cwd=ROOT,
        )
    except (OSError, subprocess.CalledProcessError):
        return None
    return completed.stdout.strip()


def build_result(
    method: dict[str, Any],
    meta: dict[str, Any],
    samples: dict[str, list[float]],
    *,
    overrides: dict[str, Any],
) -> dict[str, Any]:
    """Assemble the result document (statistics, factors, provenance)."""
    method_digest = validate.canonical_digest(method)
    execution = method.get("execution", {})
    expected_count = int(execution.get("sample_count", 0))

    # The result records the actual workload parameters; pull them from the
    # run's meta line, falling back to the method's declared defaults.
    method_parameters = method.get("parameters", {})
    parameters = {
        key: meta.get(key, default) for key, default in method_parameters.items()
    }

    now = datetime.now(timezone.utc)
    run_id = overrides.get("run_id") or (
        "desktop-event-loop-" + now.strftime("%Y%m%dT%H%M%SZ")
    )

    build = {
        "preset": overrides.get("preset") or "desktop-release-x64",
        "configuration": overrides.get("configuration") or "release",
        "compiler": {
            "name": overrides.get("compiler_name") or "clang++",
            "version": overrides.get("compiler_version") or "unknown",
        },
    }
    if overrides.get("flags_digest"):
        build["flags_digest"] = overrides["flags_digest"]

    commit = overrides.get("commit") or _git_output(["rev-parse", "HEAD"])
    if not commit:
        raise SystemExit("could not determine the commit; pass --commit")
    dirty = overrides.get("dirty")
    if dirty is None:
        # Only tracked modifications make the build inputs dirty; untracked
        # files (which are never build inputs here) must not taint the flag.
        status = _git_output(["status", "--porcelain", "--untracked-files=no"])
        dirty = bool(status)
    source = {
        "repository": overrides.get("repository") or "zuudevs/aus",
        "commit": commit,
        "dirty": bool(dirty),
    }

    environment = detect_environment(overrides)

    # Only metrics that collected the full sample count can appear in a valid
    # result; short metrics are reported through status_reasons instead.
    method_metrics = {
        metric["id"]: metric for metric in method.get("metrics", [])
    }
    metrics: list[dict[str, Any]] = []
    shortfalls: list[str] = []
    for metric_id in METRIC_IDS:
        values = samples.get(metric_id, [])
        method_metric = method_metrics.get(metric_id)
        if method_metric is None:
            continue
        if len(values) != expected_count:
            shortfalls.append(
                f"{metric_id}: collected {len(values)} of "
                f"{expected_count} samples"
            )
            continue
        statistics = {
            name: validate.compute_statistic(values, name)
            for name in method_metric.get("reported_statistics", [])
        }
        metrics.append(
            {
                "id": metric_id,
                "unit": method_metric["unit"],
                "sample_count": len(values),
                "statistics": statistics,
                "samples": values,
            }
        )

    result: dict[str, Any] = {
        "contract": "aus.measurement.result",
        "contract_version": method.get("contract_version", "1.0.0"),
        "run_id": run_id,
        "created_at": now.strftime("%Y-%m-%dT%H:%M:%SZ"),
        "status": "valid" if not shortfalls else "invalid",
        "status_reasons": shortfalls,
        "source": source,
        "build": build,
        "environment": environment,
        "method": {
            "id": method.get("id"),
            "version": method.get("version"),
            "digest": method_digest,
            "parameters": parameters,
        },
        "comparability": {"key": "", "factors": {}},
        "metrics": metrics,
        "artifacts": [],
    }

    factors: dict[str, str] = {}
    for factor in method.get("comparability_factors", []):
        value = validate._expected_factor_value(result, factor)
        if value is None:
            raise SystemExit(f"cannot derive comparability factor {factor!r}")
        factors[factor] = value
    result["comparability"] = {
        "key": validate.comparability_key(factors),
        "factors": factors,
    }
    return result


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--samples", type=Path, required=True)
    parser.add_argument("--method", type=Path, default=DEFAULT_METHOD)
    parser.add_argument("--out", type=Path, default=None)
    parser.add_argument("--preset", default=None)
    parser.add_argument("--configuration", default=None)
    parser.add_argument("--compiler-name", default=None)
    parser.add_argument("--compiler-version", default=None)
    parser.add_argument("--flags-digest", default=None)
    parser.add_argument("--commit", default=None)
    parser.add_argument(
        "--dirty",
        dest="dirty",
        action="store_true",
        default=None,
        help="force the dirty flag on (default: detected from git)",
    )
    parser.add_argument("--repository", default=None)
    parser.add_argument("--runner-class", default=None)
    parser.add_argument("--os", dest="os_name", default=None)
    parser.add_argument("--os-version", default=None)
    parser.add_argument("--architecture", default=None)
    parser.add_argument("--cpu-model", default=None)
    parser.add_argument("--logical-cpus", type=int, default=None)
    parser.add_argument("--memory-bytes", type=int, default=None)
    parser.add_argument("--run-id", default=None)
    parser.add_argument(
        "--no-validate",
        action="store_true",
        help="emit the result without cross-validating it against the method",
    )
    args = parser.parse_args(argv)

    meta, samples = read_samples(args.samples)
    method = validate.load_json(args.method)

    overrides = {
        "preset": args.preset,
        "configuration": args.configuration,
        "compiler_name": args.compiler_name,
        "compiler_version": args.compiler_version,
        "flags_digest": args.flags_digest,
        "commit": args.commit,
        "dirty": args.dirty,
        "repository": args.repository,
        "runner_class": args.runner_class,
        "os": args.os_name,
        "os_version": args.os_version,
        "architecture": args.architecture,
        "cpu_model": args.cpu_model,
        "logical_cpus": args.logical_cpus,
        "memory_bytes": args.memory_bytes,
        "run_id": args.run_id,
    }

    result = build_result(method, meta, samples, overrides=overrides)

    if not args.no_validate:
        errors = validate.validate_result_document(result, method)
        if errors:
            for error in errors:
                print(f"result: {error}", file=sys.stderr)
            return 1

    text = json.dumps(result, indent=2, sort_keys=False) + "\n"
    if args.out is not None:
        args.out.write_text(text, encoding="utf-8")
    else:
        sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())