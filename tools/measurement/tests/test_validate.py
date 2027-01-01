from __future__ import annotations

import copy
import io
import json
import math
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path

from tools.measurement import validate

ROOT = Path(__file__).resolve().parents[3]
METHOD_EXAMPLE = ROOT / "contracts" / "measurement" / "examples" / "method.example.json"
RESULT_EXAMPLE = ROOT / "contracts" / "measurement" / "examples" / "result.example.json"
ZERO_SHA = "0" * 64


def load_examples() -> tuple[dict, dict]:
    return (
        validate.load_json(METHOD_EXAMPLE),
        validate.load_json(RESULT_EXAMPLE),
    )


class ExampleTests(unittest.TestCase):
    def test_schemas_compile(self) -> None:
        validate._validator(validate.METHOD_SCHEMA_PATH)
        validate._validator(validate.RESULT_SCHEMA_PATH)

    def test_examples_validate(self) -> None:
        method, result = load_examples()
        self.assertEqual(validate.validate_method_document(method), [])
        self.assertEqual(
            validate.validate_result_document(result, method, require_clean=True),
            [],
        )

    def test_example_method_digest_and_comparability_key(self) -> None:
        method, result = load_examples()
        self.assertEqual(
            validate.canonical_digest(method), result["method"]["digest"]
        )
        self.assertEqual(
            validate.comparability_key(result["comparability"]["factors"]),
            result["comparability"]["key"],
        )


class SchemaTests(unittest.TestCase):
    def setUp(self) -> None:
        self.method, self.result = load_examples()

    def test_contract_version_accepts_v1_minor(self) -> None:
        method = copy.deepcopy(self.method)
        method["contract_version"] = "1.4.0"
        self.assertEqual(validate.validate_method_document(method), [])

        result = copy.deepcopy(self.result)
        result["contract_version"] = "1.4.0"
        self.assertEqual(
            validate.validate_result_document(result, self.method),
            [],
        )

    def test_contract_version_rejects_major_change(self) -> None:
        method = copy.deepcopy(self.method)
        method["contract_version"] = "2.0.0"
        errors = validate.validate_method_document(method)
        self.assertTrue(any("contract_version" in error for error in errors), errors)

    def test_method_rejects_unknown_top_level_field(self) -> None:
        method = copy.deepcopy(self.method)
        method["unexpected"] = True
        errors = validate.validate_method_document(method)
        self.assertTrue(any("Additional properties" in error for error in errors), errors)

    def test_result_rejects_unknown_top_level_field(self) -> None:
        result = copy.deepcopy(self.result)
        result["hostname"] = "should-not-be-recorded"
        errors = validate.validate_result_document(result)
        self.assertTrue(any("Additional properties" in error for error in errors), errors)

    def test_invalid_run_requires_reason(self) -> None:
        result = copy.deepcopy(self.result)
        result["status"] = "invalid"
        result["status_reasons"] = []
        errors = validate.validate_result_document(result)
        self.assertTrue(any("status_reasons" in error for error in errors), errors)

    def test_invalid_run_with_reason_is_allowed_without_metrics(self) -> None:
        result = copy.deepcopy(self.result)
        result["status"] = "invalid"
        result["status_reasons"] = ["harness exited before timing"]
        result["metrics"] = []
        self.assertEqual(
            validate.validate_result_document(result, self.method),
            [],
        )

    def test_valid_run_requires_metrics_and_no_reasons(self) -> None:
        result = copy.deepcopy(self.result)
        result["metrics"] = []
        errors = validate.validate_result_document(result)
        self.assertTrue(any("metrics" in error for error in errors), errors)

        result = copy.deepcopy(self.result)
        result["status_reasons"] = ["not applicable"]
        errors = validate.validate_result_document(result)
        self.assertTrue(any("status_reasons" in error for error in errors), errors)

    def test_load_json_rejects_non_finite_numbers(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "bad.json"
            path.write_text('{"value": NaN}', encoding="utf-8")
            with self.assertRaises(ValueError) as raised:
                validate.load_json(path)
            self.assertIn("non-finite", str(raised.exception))

    def test_load_json_rejects_duplicate_keys(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "duplicate.json"
            path.write_text('{"value": 1, "value": 2}', encoding="utf-8")
            with self.assertRaises(ValueError) as raised:
                validate.load_json(path)
            self.assertIn("duplicate object key", str(raised.exception))

    def test_artifact_paths_must_be_relative_forward_slash_paths(self) -> None:
        for bad_path in ("/absolute.ndjson", "C:/absolute.ndjson", "a\\b.ndjson"):
            with self.subTest(path=bad_path):
                result = copy.deepcopy(self.result)
                result["artifacts"] = [
                    {
                        "path": bad_path,
                        "role": "raw_samples",
                        "media_type": "application/x-ndjson",
                        "sha256": ZERO_SHA,
                    }
                ]
                errors = validate.validate_result_document(result)
                self.assertTrue(any("path" in error for error in errors), errors)

        result = copy.deepcopy(self.result)
        result["artifacts"] = [
            {
                "path": "../raw.ndjson",
                "role": "raw_samples",
                "media_type": "application/x-ndjson",
                "sha256": ZERO_SHA,
            }
        ]
        errors = validate.validate_result_document(result)
        self.assertTrue(any("normal relative path" in error for error in errors), errors)


class MethodSemanticTests(unittest.TestCase):
    def setUp(self) -> None:
        self.method, self.result = load_examples()

    def test_duplicate_metric_id_is_rejected(self) -> None:
        method = copy.deepcopy(self.method)
        method["metrics"].append(copy.deepcopy(method["metrics"][0]))
        errors = validate.validate_method_document(method)
        self.assertTrue(any("duplicate metric id" in error for error in errors), errors)

    def test_primary_statistic_must_be_reported(self) -> None:
        method = copy.deepcopy(self.method)
        method["metrics"][0]["reported_statistics"] = ["p95"]
        errors = validate.validate_method_document(method)
        self.assertTrue(
            any("primary_statistic" in error for error in errors), errors
        )


class ResultSemanticTests(unittest.TestCase):
    def setUp(self) -> None:
        self.method, self.result = load_examples()

    def test_sample_count_must_match_embedded_samples(self) -> None:
        result = copy.deepcopy(self.result)
        result["metrics"][0]["samples"].pop()
        errors = validate.validate_result_document(result)
        self.assertTrue(
            any("to match sample_count" in error for error in errors), errors
        )

    def test_valid_result_needs_embedded_samples_or_raw_artifact(self) -> None:
        result = copy.deepcopy(self.result)
        del result["metrics"][0]["samples"]
        errors = validate.validate_result_document(result)
        self.assertTrue(any("raw_samples artifact" in error for error in errors), errors)

        result["artifacts"] = [
            {
                "path": "artifacts/raw.ndjson",
                "role": "raw_samples",
                "media_type": "application/x-ndjson",
                "sha256": ZERO_SHA,
            }
        ]
        self.assertEqual(
            validate.validate_result_document(result, self.method),
            [],
        )

    def test_reported_statistics_must_match_embedded_samples(self) -> None:
        result = copy.deepcopy(self.result)
        result["metrics"][0]["statistics"]["median"] = 100.0
        errors = validate.validate_result_document(result)
        self.assertTrue(
            any("statistics.median" in error and "does not match" in error for error in errors),
            errors,
        )

        result = copy.deepcopy(self.result)
        result["metrics"][0]["statistics"]["p95"] = 1235.0
        errors = validate.validate_result_document(result)
        self.assertTrue(
            any("statistics.p95" in error and "does not match" in error for error in errors),
            errors,
        )

        result = copy.deepcopy(self.result)
        result["metrics"][0]["statistics"]["median"] = 1200.0 + 1e-7
        self.assertEqual(
            validate.validate_result_document(result, self.method),
            [],
        )

    def test_statistics_are_not_recomputed_from_artifact_samples(self) -> None:
        result = copy.deepcopy(self.result)
        del result["metrics"][0]["samples"]
        result["metrics"][0]["statistics"]["median"] = 100.0
        result["artifacts"] = [
            {
                "path": "artifacts/raw.ndjson",
                "role": "raw_samples",
                "media_type": "application/x-ndjson",
                "sha256": ZERO_SHA,
            }
        ]
        self.assertEqual(
            validate.validate_result_document(result, self.method),
            [],
        )

    def test_comparability_key_must_match_factors(self) -> None:
        result = copy.deepcopy(self.result)
        result["comparability"]["key"] = ZERO_SHA
        errors = validate.validate_result_document(result)
        self.assertTrue(
            any("comparability.key" in error for error in errors), errors
        )

    def test_comparability_factor_must_match_result_fields(self) -> None:
        result = copy.deepcopy(self.result)
        result["comparability"]["factors"]["build.compiler"] = "gcc 1.0.0"
        result["comparability"]["key"] = validate.comparability_key(
            result["comparability"]["factors"]
        )
        errors = validate.validate_result_document(result)
        self.assertTrue(
            any("build.compiler" in error for error in errors), errors
        )

    def test_confidence_interval_bounds_are_ordered(self) -> None:
        result = copy.deepcopy(self.result)
        result["metrics"][0]["confidence_interval"] = {
            "level": 0.95,
            "lower": 10,
            "upper": 5,
        }
        errors = validate.validate_result_document(result)
        self.assertTrue(any("lower must not" in error for error in errors), errors)

    def test_duplicate_metric_ids_are_rejected(self) -> None:
        result = copy.deepcopy(self.result)
        result["metrics"].append(copy.deepcopy(result["metrics"][0]))
        errors = validate.validate_result_document(result)
        self.assertTrue(any("duplicate metric id" in error for error in errors), errors)

    def test_duplicate_artifact_paths_are_rejected(self) -> None:
        result = copy.deepcopy(self.result)
        artifact = {
            "path": "artifacts/raw.ndjson",
            "role": "raw_samples",
            "media_type": "application/x-ndjson",
            "sha256": ZERO_SHA,
        }
        result["artifacts"] = [artifact, copy.deepcopy(artifact)]
        errors = validate.validate_result_document(result)
        self.assertTrue(any("duplicate path" in error for error in errors), errors)

    def test_require_clean_rejects_dirty_checkout(self) -> None:
        result = copy.deepcopy(self.result)
        result["source"]["dirty"] = True
        self.assertEqual(validate.validate_result_document(result, self.method), [])
        errors = validate.validate_result_document(
            result, self.method, require_clean=True
        )
        self.assertTrue(any("clean checkout" in error for error in errors), errors)


class CrossValidationTests(unittest.TestCase):
    def setUp(self) -> None:
        self.method, self.result = load_examples()

    def _refresh_key(self, result: dict) -> None:
        result["comparability"]["key"] = validate.comparability_key(
            result["comparability"]["factors"]
        )

    def test_method_version_must_match(self) -> None:
        result = copy.deepcopy(self.result)
        result["method"]["version"] = "1.0.1"
        errors = validate.validate_result_document(result, self.method)
        self.assertTrue(any("method.version" in error for error in errors), errors)

    def test_method_digest_must_match(self) -> None:
        result = copy.deepcopy(self.result)
        result["method"]["digest"] = ZERO_SHA
        errors = validate.validate_result_document(result, self.method)
        self.assertTrue(any("method.digest" in error for error in errors), errors)

    def test_method_change_invalidates_digest(self) -> None:
        method = copy.deepcopy(self.method)
        method["title"] = "Changed title without bumping the version"
        errors = validate.validate_result_document(self.result, method)
        self.assertTrue(any("canonical SHA-256" in error for error in errors), errors)

    def test_required_metric_must_be_present(self) -> None:
        result = copy.deepcopy(self.result)
        result["metrics"] = []
        errors = validate.validate_result_document(result, self.method)
        self.assertTrue(
            any("missing required metric" in error for error in errors), errors
        )

    def test_undeclared_metric_is_rejected(self) -> None:
        result = copy.deepcopy(self.result)
        extra = copy.deepcopy(result["metrics"][0])
        extra["id"] = "other_metric"
        result["metrics"].append(extra)
        errors = validate.validate_result_document(result, self.method)
        self.assertTrue(
            any("is not declared by the method" in error for error in errors), errors
        )

    def test_metric_unit_must_match_method(self) -> None:
        result = copy.deepcopy(self.result)
        result["metrics"][0]["unit"] = "ms"
        errors = validate.validate_result_document(result, self.method)
        self.assertTrue(any("unit" in error for error in errors), errors)

    def test_reported_statistics_must_match_method(self) -> None:
        result = copy.deepcopy(self.result)
        del result["metrics"][0]["statistics"]["p95"]
        errors = validate.validate_result_document(result, self.method)
        self.assertTrue(any("missing reported statistics" in error for error in errors), errors)

        result = copy.deepcopy(self.result)
        result["metrics"][0]["statistics"]["mean"] = 1203.0
        errors = validate.validate_result_document(result, self.method)
        self.assertTrue(any("not declared by the method" in error for error in errors), errors)

    def test_sample_count_must_match_method(self) -> None:
        result = copy.deepcopy(self.result)
        result["metrics"][0]["sample_count"] = 4
        result["metrics"][0]["samples"] = result["metrics"][0]["samples"][:4]
        errors = validate.validate_result_document(result, self.method)
        self.assertTrue(any("method requires" in error for error in errors), errors)

    def test_method_comparability_factors_must_be_present(self) -> None:
        result = copy.deepcopy(self.result)
        del result["comparability"]["factors"]["environment.cpu_model"]
        self._refresh_key(result)
        errors = validate.validate_result_document(result, self.method)
        self.assertTrue(
            any("missing method factor" in error for error in errors), errors
        )

    def test_build_profile_must_be_allowed_by_method(self) -> None:
        result = copy.deepcopy(self.result)
        result["build"]["configuration"] = "debug"
        result["comparability"]["factors"]["build.configuration"] = "debug"
        self._refresh_key(result)
        errors = validate.validate_result_document(result, self.method)
        self.assertTrue(
            any("not allowed by the method environment" in error for error in errors),
            errors,
        )


class StatisticsTests(unittest.TestCase):
    def test_statistic_definitions(self) -> None:
        samples = [1.0, 2.0, 3.0, 4.0, 5.0]
        self.assertEqual(validate.compute_statistic(samples, "median"), 3.0)
        self.assertEqual(validate.compute_statistic([1.0, 2.0, 3.0, 4.0], "median"), 2.5)
        self.assertEqual(validate.compute_statistic(samples, "mean"), 3.0)
        self.assertEqual(validate.compute_statistic(samples, "min"), 1.0)
        self.assertEqual(validate.compute_statistic(samples, "max"), 5.0)
        self.assertAlmostEqual(validate.compute_statistic(samples, "p95"), 4.8)
        self.assertAlmostEqual(validate.compute_statistic(samples, "p99"), 4.96)
        self.assertAlmostEqual(
            validate.compute_statistic(samples, "stdev"),
            math.sqrt(2.5),
        )

    def test_single_sample_statistics(self) -> None:
        self.assertEqual(validate.compute_statistic([7.0], "median"), 7.0)
        self.assertEqual(validate.compute_statistic([7.0], "p95"), 7.0)
        self.assertEqual(validate.compute_statistic([7.0], "stdev"), 0.0)

    def test_unknown_statistic_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            validate.compute_statistic([1.0, 2.0], "p50")


class CanonicalizationTests(unittest.TestCase):
    def test_canonical_digest_ignores_key_order_and_whitespace(self) -> None:
        first = {"b": [2, 3], "a": {"y": True, "x": "é"}}
        second = {"a": {"x": "é", "y": True}, "b": [2, 3]}
        self.assertEqual(
            validate.canonical_digest(first),
            validate.canonical_digest(second),
        )

    def test_numbers_follow_ecmascript_formatting(self) -> None:
        cases = [
            (1, "1"),
            (1.0, "1"),
            (-0.0, "0"),
            (1.5, "1.5"),
            (100.0, "100"),
            (1e16, "10000000000000000"),
            (1e20, "100000000000000000000"),
            (1e21, "1e+21"),
            (1.5e21, "1.5e+21"),
            (1e-6, "0.000001"),
            (1e-7, "1e-7"),
            (1.5e-7, "1.5e-7"),
            (1.2345678901234568e30, "1.2345678901234568e+30"),
            (-2.5, "-2.5"),
        ]
        for value, expected in cases:
            with self.subTest(value=value):
                self.assertEqual(
                    validate.canonical_json_bytes(value),
                    expected.encode("utf-8"),
                )

    def test_equivalent_numeric_spellings_share_a_digest(self) -> None:
        self.assertEqual(
            validate.canonical_digest({"parameters": {"rate": 1}}),
            validate.canonical_digest({"parameters": {"rate": 1.0}}),
        )

    def test_keys_sort_by_utf16_code_units(self) -> None:
        # U+1F600 encodes as UTF-16 surrogate pair D83D DE00, which sorts
        # before U+E000 even though its Unicode code point is larger.
        value = {"\ue000": 1, "\U0001f600": 2}
        self.assertEqual(
            validate.canonical_json_bytes(value),
            '{"\U0001f600":2,"\ue000":1}'.encode("utf-8"),
        )

    def test_unsafe_integers_are_rejected(self) -> None:
        for value in (1 << 53, -(1 << 53)):
            with self.subTest(value=value):
                with self.assertRaises(ValueError):
                    validate.canonical_json_bytes(value)

    def test_method_rejects_unsafe_integer_parameter(self) -> None:
        method, _ = load_examples()
        method["parameters"]["unsafe"] = 1 << 53
        errors = validate.validate_method_document(method)
        self.assertTrue(
            any("safe integer" in error for error in errors),
            errors,
        )

    def test_result_rejects_unsafe_integer_parameter(self) -> None:
        method, result = load_examples()
        result["method"]["parameters"]["unsafe"] = 1 << 53
        errors = validate.validate_result_document(result)
        self.assertTrue(
            any("method.parameters" in error and "safe integer" in error for error in errors),
            errors,
        )


class CommandLineTests(unittest.TestCase):
    def test_cli_accepts_valid_result(self) -> None:
        stdout = io.StringIO()
        stderr = io.StringIO()
        with redirect_stdout(stdout), redirect_stderr(stderr):
            code = validate.main(
                [
                    "result",
                    "--method",
                    str(METHOD_EXAMPLE),
                    "--require-clean",
                    str(RESULT_EXAMPLE),
                ]
            )
        self.assertEqual(code, 0, stderr.getvalue())
        self.assertIn("ok (result)", stdout.getvalue())

    def test_cli_rejects_invalid_result(self) -> None:
        method, result = load_examples()
        result["comparability"]["key"] = ZERO_SHA
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "result.json"
            path.write_text(json.dumps(result), encoding="utf-8")
            stdout = io.StringIO()
            stderr = io.StringIO()
            with redirect_stdout(stdout), redirect_stderr(stderr):
                code = validate.main(
                    [
                        "result",
                        "--method",
                        str(METHOD_EXAMPLE),
                        str(path),
                    ]
                )
        self.assertEqual(code, 1)
        self.assertIn("comparability.key", stderr.getvalue())

    def test_cli_reports_bad_json(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "bad.json"
            path.write_text("{not json", encoding="utf-8")
            stdout = io.StringIO()
            stderr = io.StringIO()
            with redirect_stdout(stdout), redirect_stderr(stderr):
                code = validate.main(["method", str(path)])
        self.assertEqual(code, 1)
        self.assertIn("invalid JSON", stderr.getvalue())


if __name__ == "__main__":
    unittest.main()
