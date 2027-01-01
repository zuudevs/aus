"""Tests for the desktop event-loop measurement report builder."""

from __future__ import annotations

import json
import tempfile
import unittest
from pathlib import Path

from tools.measurement import event_loop_report
from tools.measurement import validate

ROOT = validate.REPOSITORY_ROOT
METHOD_PATH = (
    ROOT / "contracts" / "measurement" / "methods" / "desktop-event-loop.json"
)

# Fully pinned overrides so the tests do not depend on the host or on git.
OVERRIDES = {
    "commit": "a" * 40,
    "dirty": False,
    "repository": "zuudevs/aus",
    "preset": "desktop-release-x64",
    "configuration": "release",
    "compiler_name": "clang++",
    "compiler_version": "18.1.8",
    "runner_class": "local",
    "os": "windows",
    "os_version": "10.0",
    "architecture": "amd64",
    "cpu_model": "Test CPU",
    "logical_cpus": 8,
    "memory_bytes": 8 * 1024 * 1024 * 1024,
    "run_id": "desktop-event-loop-test",
}


def write_samples(path: Path, metric_values: dict[str, list[float]]) -> None:
    lines = [
        json.dumps(
            {
                "record": "meta",
                "warmup_ms": 2000,
                "idle_window_ms": 3000,
                "inter_sample_gap_ms": 500,
                "latency_inject_interval_ms": 200,
                "latency_timeout_ms": 1000,
                "sample_count": 7,
                "latency_attempts": 7,
                "complete": True,
            }
        )
    ]
    for metric, values in metric_values.items():
        for index, value in enumerate(values):
            lines.append(
                json.dumps(
                    {
                        "record": "sample",
                        "metric": metric,
                        "index": index,
                        "value": value,
                    }
                )
            )
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


class EventLoopReportTests(unittest.TestCase):
    def setUp(self) -> None:
        self.method = validate.load_json(METHOD_PATH)

    def test_full_run_produces_a_valid_result(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            samples_path = Path(tmp) / "samples.jsonl"
            write_samples(
                samples_path,
                {
                    "idle_cpu": [2.0 + i * 0.1 for i in range(7)],
                    "wakeups": [60.0 - i * 0.1 for i in range(7)],
                    "input_frame_latency": [18.0 + i * 0.1 for i in range(7)],
                },
            )
            meta, samples = event_loop_report.read_samples(samples_path)
            result = event_loop_report.build_result(
                self.method, meta, samples, overrides=dict(OVERRIDES)
            )

            self.assertEqual(result["status"], "valid")
            self.assertEqual(result["status_reasons"], [])
            self.assertEqual(len(result["metrics"]), 3)
            for metric in result["metrics"]:
                self.assertEqual(metric["sample_count"], 7)
                self.assertEqual(len(metric["samples"]), 7)
                self.assertIn("median", metric["statistics"])

            errors = validate.validate_result_document(result, self.method)
            self.assertEqual(errors, [])

    def test_short_metric_is_omitted_and_run_marked_invalid(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            samples_path = Path(tmp) / "samples.jsonl"
            write_samples(
                samples_path,
                {
                    "idle_cpu": [2.0] * 7,
                    "wakeups": [60.0] * 7,
                    "input_frame_latency": [18.0] * 3,  # short of 7
                },
            )
            meta, samples = event_loop_report.read_samples(samples_path)
            result = event_loop_report.build_result(
                self.method, meta, samples, overrides=dict(OVERRIDES)
            )

            self.assertEqual(result["status"], "invalid")
            self.assertTrue(result["status_reasons"])
            metric_ids = {metric["id"] for metric in result["metrics"]}
            self.assertNotIn("input_frame_latency", metric_ids)
            self.assertIn("idle_cpu", metric_ids)
            self.assertIn("wakeups", metric_ids)

            # An invalid run is still a well-formed document.
            errors = validate.validate_result_document(result, self.method)
            self.assertEqual(errors, [])

    def test_comparability_key_matches_factors(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            samples_path = Path(tmp) / "samples.jsonl"
            write_samples(
                samples_path,
                {
                    "idle_cpu": [2.0] * 7,
                    "wakeups": [60.0] * 7,
                    "input_frame_latency": [18.0] * 7,
                },
            )
            meta, samples = event_loop_report.read_samples(samples_path)
            result = event_loop_report.build_result(
                self.method, meta, samples, overrides=dict(OVERRIDES)
            )
            factors = result["comparability"]["factors"]
            self.assertEqual(
                result["comparability"]["key"],
                validate.comparability_key(factors),
            )
            for factor in self.method["comparability_factors"]:
                self.assertIn(factor, factors)


if __name__ == "__main__":
    unittest.main()