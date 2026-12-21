/**
 * TOTP binding benchmark.
 *
 * Measurement contract:
 * - Measures the public JavaScript binding + WebAssembly call end-to-end.
 * - WASM loading/compilation and init() are excluded from timed regions.
 * - Sync and async APIs are measured separately. Async results are sequential
 *   await-throughput and include Promise/await overhead; they are not a measure
 *   of parallel request throughput or raw SHA primitive throughput.
 * - String and Uint8Array inputs are measured separately because their copy/
 *   encoding paths differ in the JS binding.
 * - Each case receives the same fixed secret, timestamp, timeStep and digits.
 * - Every case is warmed up once, then measured over multiple samples.
 * - Cases rotate their starting position each sample to reduce fixed-order bias.
 * - Reported central value is the median sample, not the fastest sample.
 *
 * Run from this directory with:
 *   node ./tests/bench.js
 *
 * Optional environment variables:
 *   TOTP_BENCH_WARMUP=10000
 *   TOTP_BENCH_ITERATIONS=50000
 *   TOTP_BENCH_SAMPLES=7
 */

import os from "node:os";
import { performance } from "node:perf_hooks";
import {
	init,
	processSHA1,
	processSHA1Sync,
	processSHA256,
	processSHA256Sync,
	processSHA512,
	processSHA512Sync,
} from "../src/totp.js";

function readIntegerEnv(name, fallback, minimum) {
	const raw = process.env[name];
	if (raw === undefined || raw === "") return fallback;

	const value = Number(raw);
	if (!Number.isSafeInteger(value) || value < minimum) {
		throw new Error(`${name} must be a safe integer >= ${minimum}; received ${JSON.stringify(raw)}`);
	}
	return value;
}

const WARMUP = readIntegerEnv("TOTP_BENCH_WARMUP", 10_000, 0);
const ITERATIONS = readIntegerEnv("TOTP_BENCH_ITERATIONS", 50_000, 1);
const SAMPLES = readIntegerEnv("TOTP_BENCH_SAMPLES", 7, 3);

const OPTIONS = Object.freeze({ time: 59, timeStep: 30, digits: 8 });
const encoder = new TextEncoder();

const algorithms = [
	{
		name: "SHA-1",
		secret: "12345678901234567890",
		base32: "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ",
		expected: "94287082",
		async: processSHA1,
		sync: processSHA1Sync,
	},
	{
		name: "SHA-256",
		secret: "12345678901234567890123456789012",
		base32: "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZA====",
		expected: "46119246",
		async: processSHA256,
		sync: processSHA256Sync,
	},
	{
		name: "SHA-512",
		secret: "1234567890123456789012345678901234567890123456789012345678901234",
		base32: "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNA=",
		expected: "90693936",
		async: processSHA512,
		sync: processSHA512Sync,
	},
];

function assertValidResult(result, algorithm, label) {
	if (result.status !== 0) {
		throw new Error(`${label}: unexpected status ${result.status}`);
	}
	if (result.base32 !== algorithm.base32) {
		throw new Error(`${label}: Base32 output mismatch`);
	}
	if (result.otp !== algorithm.expected) {
		throw new Error(`${label}: expected OTP ${algorithm.expected}, received ${result.otp}`);
	}
}

function median(values) {
	const sorted = [...values].sort((a, b) => a - b);
	const middle = Math.floor(sorted.length / 2);
	return sorted.length % 2 === 0
		? (sorted[middle - 1] + sorted[middle]) / 2
		: sorted[middle];
}

function formatNumber(value, fractionDigits = 2) {
	return value.toLocaleString("en-US", {
		minimumFractionDigits: fractionDigits,
		maximumFractionDigits: fractionDigits,
	});
}

async function warmUp(benchmarkCase) {
	let last;

	if (benchmarkCase.isAsync) {
		for (let i = 0; i < WARMUP; i++) {
			last = await benchmarkCase.run();
		}
	} else {
		for (let i = 0; i < WARMUP; i++) {
			last = benchmarkCase.run();
		}
	}

	assertValidResult(last, benchmarkCase.algorithm, `${benchmarkCase.label} warm-up`);
}

async function measure(benchmarkCase) {
	let last;
	const start = performance.now();

	if (benchmarkCase.isAsync) {
		for (let i = 0; i < ITERATIONS; i++) {
			last = await benchmarkCase.run();
		}
	} else {
		for (let i = 0; i < ITERATIONS; i++) {
			last = benchmarkCase.run();
		}
	}

	const elapsedMs = performance.now() - start;
	assertValidResult(last, benchmarkCase.algorithm, `${benchmarkCase.label} measured run`);
	return elapsedMs;
}

await init();

const benchmarkCases = [];
for (const algorithm of algorithms) {
	const inputs = [
		{ name: "string", value: algorithm.secret },
		{ name: "Uint8Array", value: encoder.encode(algorithm.secret) },
	];

	for (const input of inputs) {
		benchmarkCases.push({
			label: `${algorithm.name} | sync | ${input.name}`,
			algorithm,
			isAsync: false,
			run: () => algorithm.sync(input.value, OPTIONS),
		});
		benchmarkCases.push({
			label: `${algorithm.name} | async sequential | ${input.name}`,
			algorithm,
			isAsync: true,
			run: () => algorithm.async(input.value, OPTIONS),
		});
	}
}

console.log("TOTP binding benchmark");
console.log(`Node.js : ${process.version}`);
console.log(`V8      : ${process.versions.v8}`);
console.log(`Platform: ${process.platform}/${process.arch}`);
console.log(`CPU     : ${os.cpus()[0]?.model ?? "unknown"} (${os.cpus().length} logical CPUs)`);
console.log(`Config  : warm-up=${WARMUP.toLocaleString("en-US")}, iterations/sample=${ITERATIONS.toLocaleString("en-US")}, samples=${SAMPLES}`);
console.log("Scope   : JS binding + WASM call; initialization excluded");
console.log("Note    : async sequential results include Promise/await overhead\n");

// Warm every case before collecting any timed samples.
for (const benchmarkCase of benchmarkCases) {
	await warmUp(benchmarkCase);
}

const measurements = new Map(benchmarkCases.map((item) => [item.label, []]));
for (let sample = 0; sample < SAMPLES; sample++) {
	// Rotate order between samples to reduce systematic order/thermal bias.
	const offset = sample % benchmarkCases.length;
	const orderedCases = benchmarkCases.slice(offset).concat(benchmarkCases.slice(0, offset));

	for (const benchmarkCase of orderedCases) {
		const elapsedMs = await measure(benchmarkCase);
		measurements.get(benchmarkCase.label).push(elapsedMs);
	}
}

console.log("\nResults (median of samples)");
console.log("Benchmark                                      median ms     us/op       ops/sec     min..max ms");
console.log("------------------------------------------------------------------------------------------------");

for (const benchmarkCase of benchmarkCases) {
	const samples = measurements.get(benchmarkCase.label);
	const medianMs = median(samples);
	const minMs = Math.min(...samples);
	const maxMs = Math.max(...samples);
	const microsecondsPerOperation = (medianMs * 1000) / ITERATIONS;
	const operationsPerSecond = (ITERATIONS / medianMs) * 1000;

	console.log(
		`${benchmarkCase.label.padEnd(46)} ${formatNumber(medianMs, 2).padStart(9)} ` +
		`${formatNumber(microsecondsPerOperation, 3).padStart(10)} ` +
		`${Math.round(operationsPerSecond).toLocaleString("en-US").padStart(12)} ` +
		`${formatNumber(minMs, 2)}..${formatNumber(maxMs, 2)}`,
	);
}

console.log("\nInterpretation");
console.log("- Compare sync cases with sync cases, and async-sequential cases with async-sequential cases.");
console.log("- Async numbers include the JavaScript Promise/await path; they are not raw WASM hash timings.");
console.log("- String and Uint8Array cases include their respective binding input-conversion costs.");
console.log("- Use the median across samples; min/max are shown only to expose run-to-run spread.");
