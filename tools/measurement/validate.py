"""Validate measurement methods and results against the versioned contract.

The JSON Schemas live in ``contracts/measurement/v1``. Schema validation covers
the document shape; the checks below cover rules that JSON Schema cannot
express, such as matching sample counts, canonical digests, and cross-document
consistency between a result and its method.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import sys
from functools import lru_cache
from pathlib import Path
from typing import Any, NoReturn

from jsonschema import Draft202012Validator
from jsonschema.exceptions import SchemaError

REPOSITORY_ROOT = Path(__file__).resolve().parents[2]
CONTRACT_DIR = REPOSITORY_ROOT / "contracts" / "measurement" / "v1"
METHOD_SCHEMA_PATH = CONTRACT_DIR / "method.schema.json"
RESULT_SCHEMA_PATH = CONTRACT_DIR / "result.schema.json"


def _reject_constant(value: str) -> NoReturn:
    raise ValueError(f"non-finite number {value!r} is not allowed")


def _no_duplicate_keys(pairs: list[tuple[str, Any]]) -> dict[str, Any]:
    result: dict[str, Any] = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate object key {key!r}")
        result[key] = value
    return result


def load_json(path: Path) -> Any:
    """Parse JSON strictly: reject duplicate keys and NaN/Infinity."""
    text = path.read_text(encoding="utf-8")
    return json.loads(
        text,
        parse_constant=_reject_constant,
        object_pairs_hook=_no_duplicate_keys,
    )


_MAX_SAFE_INTEGER = (1 << 53) - 1


def _canonical_number(value: int | float) -> str:
    """Serialize a JSON number like ECMAScript Number::toString (RFC 8785)."""
    if isinstance(value, bool):
        raise ValueError(f"boolean {value!r} is not a JSON number")
    if isinstance(value, int):
        if abs(value) > _MAX_SAFE_INTEGER:
            raise ValueError(
                f"integer {value} is outside the IEEE-754 safe integer range"
            )
        if value == 0:
            return "0"
        number = float(value)
    else:
        number = value
    if not math.isfinite(number):
        raise ValueError(f"non-finite number {number!r} is not allowed")
    if number == 0:
        return "0"

    negative = number < 0
    text = repr(abs(number))
    if "e" in text:
        mantissa, exponent_text = text.split("e")
        exponent = int(exponent_text)
    else:
        mantissa = text
        exponent = 0
    if "." in mantissa:
        integer_part, fraction_part = mantissa.split(".")
    else:
        integer_part, fraction_part = mantissa, ""
    raw_digits = integer_part + fraction_part
    point = len(integer_part) + exponent
    digits = raw_digits.lstrip("0")
    point -= len(raw_digits) - len(digits)
    digits = digits.rstrip("0")
    if not digits:
        return "0"

    digit_count = len(digits)
    if digit_count <= point <= 21:
        body = digits + "0" * (point - digit_count)
    elif 0 < point <= 21:
        body = digits[:point] + "." + digits[point:]
    elif -6 < point <= 0:
        body = "0." + "0" * (-point) + digits
    else:
        exponent_out = point - 1
        if digit_count == 1:
            mantissa_out = digits
        else:
            mantissa_out = digits[0] + "." + digits[1:]
        sign = "+" if exponent_out > 0 else "-"
        body = f"{mantissa_out}e{sign}{abs(exponent_out)}"
    return ("-" if negative else "") + body


def _utf16_key(text: str) -> bytes:
    return text.encode("utf-16-be")


def _canonical_json(value: Any) -> str:
    if value is None:
        return "null"
    if value is True:
        return "true"
    if value is False:
        return "false"
    if isinstance(value, (int, float)):
        return _canonical_number(value)
    if isinstance(value, str):
        return json.dumps(value, ensure_ascii=False)
    if isinstance(value, list):
        return "[" + ",".join(_canonical_json(item) for item in value) + "]"
    if isinstance(value, dict):
        for key in value:
            if not isinstance(key, str):
                raise ValueError(f"object key {key!r} is not a string")
        items = (
            json.dumps(key, ensure_ascii=False)
            + ":"
            + _canonical_json(value[key])
            for key in sorted(value, key=_utf16_key)
        )
        return "{" + ",".join(items) + "}"
    raise ValueError(f"value of type {type(value).__name__} is not JSON")


def canonical_json_bytes(value: Any) -> bytes:
    """Encode JSON as RFC 8785 JCS: UTF-16 key order, ES number formatting."""
    return _canonical_json(value).encode("utf-8")


def canonical_digest(value: Any) -> str:
    """SHA-256 of the canonical JSON encoding, as lowercase hex."""
    return hashlib.sha256(canonical_json_bytes(value)).hexdigest()


def comparability_key(factors: dict[str, str]) -> str:
    """SHA-256 of the canonical JSON encoding of comparability factors."""
    return canonical_digest(factors)


@lru_cache(maxsize=None)
def _validator(schema_path: Path) -> Draft202012Validator:
    schema = json.loads(schema_path.read_text(encoding="utf-8"))
    Draft202012Validator.check_schema(schema)
    return Draft202012Validator(schema)


def _schema_errors(data: Any, schema_path: Path) -> list[str]:
    errors: list[str] = []
    try:
        validator = _validator(schema_path)
    except (OSError, json.JSONDecodeError, SchemaError) as error:
        return [f"schema {schema_path} is not usable: {error}"]

    for error in sorted(
        validator.iter_errors(data),
        key=lambda item: (tuple(str(p) for p in item.absolute_path), item.message),
    ):
        location = ".".join(str(part) for part in error.absolute_path) or "<root>"
        errors.append(f"{location}: {error.message}")
    return errors


def _method_semantic_errors(data: Any) -> list[str]:
    errors: list[str] = []
    if not isinstance(data, dict):
        return errors

    try:
        canonical_digest(data)
    except ValueError as error:
        errors.append(f"document: cannot be canonicalized: {error}")

    metrics = data.get("metrics")
    if isinstance(metrics, list):
        seen: set[str] = set()
        for index, metric in enumerate(metrics):
            if not isinstance(metric, dict):
                continue
            metric_id = metric.get("id")
            if isinstance(metric_id, str):
                if metric_id in seen:
                    errors.append(f"metrics[{index}]: duplicate metric id {metric_id!r}")
                seen.add(metric_id)
            reported = metric.get("reported_statistics")
            primary = metric.get("primary_statistic")
            if (
                isinstance(reported, list)
                and isinstance(primary, str)
                and primary not in reported
            ):
                errors.append(
                    f"metrics[{index}]: primary_statistic {primary!r} is not "
                    "listed in reported_statistics"
                )
    return errors


def validate_method_document(data: Any) -> list[str]:
    """Validate a measurement method document and return error messages."""
    errors = _schema_errors(data, METHOD_SCHEMA_PATH)
    errors.extend(_method_semantic_errors(data))
    return errors


KNOWN_FACTORS = frozenset(
    {
        "build.preset",
        "build.configuration",
        "build.compiler",
        "build.flags_digest",
        "environment.os",
        "environment.os_version",
        "environment.architecture",
        "environment.cpu_model",
        "environment.logical_cpus",
        "environment.memory_bytes",
        "environment.display",
        "environment.renderer",
        "environment.gpu_model",
        "environment.power_plan",
        "environment.runner_class",
        "method.version",
        "method.digest",
        "parameters",
    }
)


def _expected_factor_value(data: dict[str, Any], name: str) -> str | None:
    """Derive the canonical string for a known comparability factor."""
    build = data.get("build") if isinstance(data.get("build"), dict) else {}
    environment = (
        data.get("environment") if isinstance(data.get("environment"), dict) else {}
    )
    method = data.get("method") if isinstance(data.get("method"), dict) else {}

    if name == "build.preset":
        value: Any = build.get("preset")
    elif name == "build.configuration":
        value = build.get("configuration")
    elif name == "build.compiler":
        compiler = build.get("compiler")
        if not isinstance(compiler, dict):
            return None
        name_part = compiler.get("name")
        version_part = compiler.get("version")
        if not isinstance(name_part, str) or not isinstance(version_part, str):
            return None
        return f"{name_part} {version_part}"
    elif name == "build.flags_digest":
        value = build.get("flags_digest")
    elif name == "environment.os":
        value = environment.get("os")
    elif name == "environment.os_version":
        value = environment.get("os_version")
    elif name == "environment.architecture":
        value = environment.get("architecture")
    elif name == "environment.cpu_model":
        value = environment.get("cpu_model")
    elif name == "environment.logical_cpus":
        logical_cpus = environment.get("logical_cpus")
        return str(logical_cpus) if isinstance(logical_cpus, int) else None
    elif name == "environment.memory_bytes":
        memory_bytes = environment.get("memory_bytes")
        return str(memory_bytes) if isinstance(memory_bytes, int) else None
    elif name == "environment.display":
        display = environment.get("display")
        if not isinstance(display, dict):
            return None
        width = display.get("width_px")
        height = display.get("height_px")
        scale = display.get("scale_percent")
        if not all(isinstance(part, int) for part in (width, height, scale)):
            return None
        return f"{width}x{height}@{scale}"
    elif name == "environment.renderer":
        value = environment.get("renderer")
    elif name == "environment.gpu_model":
        value = environment.get("gpu_model")
    elif name == "environment.power_plan":
        value = environment.get("power_plan")
    elif name == "environment.runner_class":
        value = environment.get("runner_class")
    elif name == "method.version":
        value = method.get("version")
    elif name == "method.digest":
        value = method.get("digest")
    elif name == "parameters":
        parameters = method.get("parameters")
        if not isinstance(parameters, dict):
            return None
        try:
            return canonical_json_bytes(parameters).decode("utf-8")
        except ValueError:
            return None
    else:
        return None

    return value if isinstance(value, str) and value else None


STATISTIC_NAMES = frozenset({"median", "mean", "min", "max", "p95", "p99", "stdev"})
STATISTIC_TOLERANCE = 1e-9


def _percentile(ordered: list[float], fraction: float) -> float:
    """Linear interpolation between closest ranks (the common R-7/numpy rule)."""
    if len(ordered) == 1:
        return float(ordered[0])
    position = (len(ordered) - 1) * fraction
    lower = math.floor(position)
    upper = math.ceil(position)
    if lower == upper:
        return float(ordered[lower])
    weight = position - lower
    return float(
        ordered[lower] + (ordered[upper] - ordered[lower]) * weight
    )


def compute_statistic(samples: list[float], name: str) -> float:
    """Compute one declared statistic from raw samples."""
    ordered = sorted(float(value) for value in samples)
    if name == "median":
        middle = len(ordered) // 2
        if len(ordered) % 2:
            return ordered[middle]
        return (ordered[middle - 1] + ordered[middle]) / 2.0
    if name == "mean":
        return math.fsum(ordered) / len(ordered)
    if name == "min":
        return ordered[0]
    if name == "max":
        return ordered[-1]
    if name == "p95":
        return _percentile(ordered, 0.95)
    if name == "p99":
        return _percentile(ordered, 0.99)
    if name == "stdev":
        if len(ordered) < 2:
            return 0.0
        mean = math.fsum(ordered) / len(ordered)
        variance = math.fsum((value - mean) ** 2 for value in ordered) / (
            len(ordered) - 1
        )
        return math.sqrt(variance)
    raise ValueError(f"unknown statistic {name!r}")


def _statistics_errors(index: int, metric: dict[str, Any]) -> list[str]:
    errors: list[str] = []
    samples = metric.get("samples")
    statistics = metric.get("statistics")
    if not isinstance(samples, list) or not samples or not isinstance(statistics, dict):
        return errors

    numeric_samples: list[float] = []
    for sample in samples:
        if isinstance(sample, bool) or not isinstance(sample, (int, float)):
            return errors
        try:
            numeric = float(sample)
        except OverflowError:
            errors.append(
                f"metrics[{index}].samples: values must be finite numbers"
            )
            return errors
        if not math.isfinite(numeric):
            errors.append(
                f"metrics[{index}].samples: values must be finite numbers"
            )
            return errors
        numeric_samples.append(numeric)

    for name, reported in statistics.items():
        if name not in STATISTIC_NAMES:
            continue
        if isinstance(reported, bool) or not isinstance(reported, (int, float)):
            continue
        expected = compute_statistic(numeric_samples, name)
        if not math.isclose(
            float(reported),
            expected,
            rel_tol=STATISTIC_TOLERANCE,
            abs_tol=STATISTIC_TOLERANCE,
        ):
            errors.append(
                f"metrics[{index}].statistics.{name}: reported {reported!r} "
                f"does not match {expected!r} computed from embedded samples"
            )
    return errors


def _result_semantic_errors(
    data: Any,
    *,
    require_clean: bool,
) -> list[str]:
    errors: list[str] = []
    if not isinstance(data, dict):
        return errors

    if require_clean:
        source = data.get("source")
        if not isinstance(source, dict) or source.get("dirty") is not False:
            errors.append("source.dirty: release evidence requires a clean checkout")

    method = data.get("method")
    if isinstance(method, dict) and isinstance(method.get("parameters"), dict):
        try:
            canonical_json_bytes(method["parameters"])
        except ValueError as error:
            errors.append(f"method.parameters: cannot be canonicalized: {error}")

    metrics = data.get("metrics")
    valid_status = data.get("status") == "valid"
    artifacts = data.get("artifacts")
    metric_list = metrics if isinstance(metrics, list) else []
    artifact_list = artifacts if isinstance(artifacts, list) else []

    seen_metric_ids: set[str] = set()
    for index, metric in enumerate(metric_list):
        if not isinstance(metric, dict):
            continue
        metric_id = metric.get("id")
        if isinstance(metric_id, str):
            if metric_id in seen_metric_ids:
                errors.append(f"metrics[{index}]: duplicate metric id {metric_id!r}")
            seen_metric_ids.add(metric_id)

        sample_count = metric.get("sample_count")
        samples = metric.get("samples")
        if isinstance(samples, list):
            if not samples:
                errors.append(f"metrics[{index}].samples: must not be empty")
            elif isinstance(sample_count, int) and len(samples) != sample_count:
                errors.append(
                    f"metrics[{index}].samples: expected {sample_count} values "
                    f"to match sample_count, got {len(samples)}"
                )
        errors.extend(_statistics_errors(index, metric))
        interval = metric.get("confidence_interval")
        if isinstance(interval, dict):
            lower = interval.get("lower")
            upper = interval.get("upper")
            if (
                isinstance(lower, (int, float))
                and isinstance(upper, (int, float))
                and lower > upper
            ):
                errors.append(
                    f"metrics[{index}].confidence_interval: lower must not "
                    "exceed upper"
                )

    has_raw_artifact = any(
        isinstance(artifact, dict) and artifact.get("role") == "raw_samples"
        for artifact in artifact_list
    )
    if valid_status:
        for index, metric in enumerate(metric_list):
            if not isinstance(metric, dict):
                continue
            samples = metric.get("samples")
            has_embedded_samples = isinstance(samples, list) and len(samples) > 0
            if not has_embedded_samples and not has_raw_artifact:
                errors.append(
                    f"metrics[{index}]: needs embedded samples or a raw_samples "
                    "artifact"
                )

    seen_paths: set[str] = set()
    for index, artifact in enumerate(artifact_list):
        if not isinstance(artifact, dict):
            continue
        path = artifact.get("path")
        if not isinstance(path, str):
            continue
        segments = path.split("/")
        if any(segment in {"", ".", ".."} for segment in segments):
            errors.append(
                f"artifacts[{index}].path: must be a normal relative path, "
                f"got {path!r}"
            )
        if path in seen_paths:
            errors.append(f"artifacts[{index}].path: duplicate path {path!r}")
        seen_paths.add(path)

    comparability = data.get("comparability")
    if isinstance(comparability, dict):
        factors = comparability.get("factors")
        key = comparability.get("key")
        if isinstance(factors, dict):
            if isinstance(key, str):
                try:
                    expected = comparability_key(factors)
                except ValueError as error:
                    errors.append(
                        f"comparability.factors: cannot be canonicalized: {error}"
                    )
                else:
                    if key != expected:
                        errors.append(
                            "comparability.key: does not match SHA-256 of canonical "
                            f"factors (expected {expected})"
                        )
            for factor_name, factor_value in factors.items():
                if factor_name not in KNOWN_FACTORS:
                    continue
                derived = _expected_factor_value(data, factor_name)
                if derived is None:
                    errors.append(
                        f"comparability.factors.{factor_name}: result does not "
                        "provide the field needed to derive this factor"
                    )
                elif isinstance(factor_value, str) and factor_value != derived:
                    errors.append(
                        f"comparability.factors.{factor_name}: expected "
                        f"{derived!r} from the result fields, got "
                        f"{factor_value!r}"
                    )

    return errors


def _cross_check_errors(data: dict[str, Any], method: Any) -> list[str]:
    errors: list[str] = []
    method_ref = data.get("method")
    if not isinstance(method_ref, dict):
        return errors
    if not isinstance(method, dict):
        return ["method: method document must be a JSON object"]

    try:
        digest = canonical_digest(method)
    except ValueError as error:
        errors.append(f"method: cannot be canonicalized: {error}")
        digest = None
    if digest is not None and method_ref.get("digest") != digest:
        errors.append(
            "method.digest: does not match canonical SHA-256 of the method "
            f"document (expected {digest})"
        )
    for field in ("id", "version"):
        if method_ref.get(field) != method.get(field):
            errors.append(
                f"method.{field}: result references {method_ref.get(field)!r} "
                f"but method document is {method.get(field)!r}"
            )

    method_metrics = method.get("metrics")
    if isinstance(method_metrics, list):
        method_metric_by_id: dict[str, dict[str, Any]] = {}
        for metric in method_metrics:
            if isinstance(metric, dict) and isinstance(metric.get("id"), str):
                method_metric_by_id[metric["id"]] = metric

        result_metrics = data.get("metrics")
        result_list = result_metrics if isinstance(result_metrics, list) else []
        seen_result_ids: set[str] = set()
        for index, metric in enumerate(result_list):
            if not isinstance(metric, dict):
                continue
            metric_id = metric.get("id")
            if not isinstance(metric_id, str):
                continue
            seen_result_ids.add(metric_id)
            method_metric = method_metric_by_id.get(metric_id)
            if method_metric is None:
                errors.append(
                    f"metrics[{index}].id: metric {metric_id!r} is not declared "
                    "by the method"
                )
                continue
            if metric.get("unit") != method_metric.get("unit"):
                errors.append(
                    f"metrics[{index}].unit: expected {method_metric.get('unit')!r} "
                    f"from the method, got {metric.get('unit')!r}"
                )
            reported = method_metric.get("reported_statistics")
            statistics = metric.get("statistics")
            if isinstance(reported, list) and isinstance(statistics, dict):
                missing = [name for name in reported if name not in statistics]
                extra = [name for name in statistics if name not in reported]
                if missing:
                    errors.append(
                        f"metrics[{index}].statistics: missing reported "
                        f"statistics {missing}"
                    )
                if extra:
                    errors.append(
                        f"metrics[{index}].statistics: statistics not declared "
                        f"by the method {extra}"
                    )

            execution = method.get("execution")
            if isinstance(execution, dict):
                expected_count = execution.get("sample_count")
                if expected_count != metric.get("sample_count"):
                    errors.append(
                        f"metrics[{index}].sample_count: method requires "
                        f"{expected_count!r}, got {metric.get('sample_count')!r}"
                    )

        if data.get("status") == "valid":
            for metric_id, method_metric in method_metric_by_id.items():
                is_required = method_metric.get("required", True)
                if is_required and metric_id not in seen_result_ids:
                    errors.append(
                        f"metrics: valid result is missing required metric "
                        f"{metric_id!r}"
                    )

    comparability = data.get("comparability")
    factors = (
        comparability.get("factors")
        if isinstance(comparability, dict)
        and isinstance(comparability.get("factors"), dict)
        else {}
    )
    declared_factors = method.get("comparability_factors")
    if isinstance(declared_factors, list):
        for factor in declared_factors:
            if isinstance(factor, str) and factor not in factors:
                errors.append(
                    f"comparability.factors: missing method factor {factor!r}"
                )

    environment = data.get("environment")
    method_environment = method.get("environment")
    if isinstance(environment, dict) and isinstance(method_environment, dict):
        profiles = method_environment.get("build_profiles")
        build = data.get("build")
        configuration = build.get("configuration") if isinstance(build, dict) else None
        if isinstance(profiles, list) and configuration not in profiles:
            errors.append(
                f"build.configuration: {configuration!r} is not allowed by the "
                f"method environment {profiles!r}"
            )
        runner_classes = method_environment.get("runner_classes")
        runner_class = environment.get("runner_class")
        if isinstance(runner_classes, list) and runner_class not in runner_classes:
            errors.append(
                f"environment.runner_class: {runner_class!r} is not allowed by "
                f"the method environment {runner_classes!r}"
            )

    return errors


def validate_result_document(
    data: Any,
    method_data: Any | None = None,
    *,
    require_clean: bool = False,
) -> list[str]:
    """Validate a measurement result, optionally against its method."""
    errors = _schema_errors(data, RESULT_SCHEMA_PATH)
    errors.extend(_result_semantic_errors(data, require_clean=require_clean))
    if method_data is not None:
        method_errors = validate_method_document(method_data)
        errors.extend(f"method: {error}" for error in method_errors)
        if isinstance(data, dict) and not method_errors:
            errors.extend(_cross_check_errors(data, method_data))
    return errors


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("kind", choices=("method", "result"))
    parser.add_argument("files", nargs="+", type=Path)
    parser.add_argument(
        "--method",
        type=Path,
        default=None,
        help="method document used to cross-validate result files",
    )
    parser.add_argument(
        "--require-clean",
        action="store_true",
        help="reject results whose source checkout was dirty",
    )
    args = parser.parse_args(argv)

    if args.method is not None and args.kind != "result":
        parser.error("--method is only valid when validating results")
    if args.require_clean and args.kind != "result":
        parser.error("--require-clean is only valid when validating results")

    method_data: Any | None = None
    if args.method is not None:
        try:
            method_data = load_json(args.method)
        except (OSError, ValueError, json.JSONDecodeError) as error:
            print(f"{args.method}: cannot load method: {error}", file=sys.stderr)
            return 1

    failed = False
    for path in args.files:
        try:
            data = load_json(path)
        except (OSError, ValueError, json.JSONDecodeError) as error:
            print(f"{path}: invalid JSON: {error}", file=sys.stderr)
            failed = True
            continue

        if args.kind == "method":
            errors = validate_method_document(data)
        else:
            errors = validate_result_document(
                data,
                method_data,
                require_clean=args.require_clean,
            )

        if errors:
            failed = True
            for error in errors:
                print(f"{path}: {error}", file=sys.stderr)
        else:
            print(f"{path}: ok ({args.kind})")

    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
