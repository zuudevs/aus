/**
 * TOTP correctness and conformance tests.
 *
 * Standards covered:
 * - RFC 6238 Appendix B: TOTP vectors for HMAC-SHA1 / SHA-256 / SHA-512.
 * - RFC 4226: dynamic truncation and 6..8 decimal digit output rules.
 * - RFC 4648 Sections 6 and 10: padded Base32 encoding and test vectors.
 * - Implementation contract in totp.cpp: secret length 1..64 bytes,
 *   timeStep >= 1, digits 6..8, status 0/1/2.
 *
 * Additional differential tests use Node.js crypto as an independent HMAC
 * reference. No third-party test dependencies are required.
 *
 * Run from this directory with:
 *   node ./tests/index.js
 */

import nodeAssert from "node:assert/strict";
import { createHmac } from "node:crypto";
import {
	init,
	processSHA1,
	processSHA1Sync,
	processSHA256,
	processSHA256Sync,
	processSHA512,
	processSHA512Sync,
} from "../src/totp.js";

const STATUS = Object.freeze({
	OK: 0,
	INVALID_LENGTH: 1,
	INVALID_PARAMETER: 2,
});

const encoder = new TextEncoder();
const counters = { passed: 0, failed: 0, assertions: 0 };
const assert = {
	equal(...args) {
		counters.assertions++;
		return nodeAssert.equal(...args);
	},
	deepEqual(...args) {
		counters.assertions++;
		return nodeAssert.deepEqual(...args);
	},
	match(...args) {
		counters.assertions++;
		return nodeAssert.match(...args);
	},
};

async function test(name, callback) {
	try {
		await callback();
		counters.passed++;
		console.log(`PASS ${name}`);
	} catch (error) {
		counters.failed++;
		console.error(`FAIL ${name}`);
		console.error(error?.stack ?? error);
	}
}

function assertSuccess(result, expectedOtp, expectedBase32, label) {
	assert.equal(result.status, STATUS.OK, `${label}: status`);
	assert.equal(result.base32, expectedBase32, `${label}: Base32`);
	assert.equal(result.otp, expectedOtp, `${label}: OTP`);
	assert.match(result.otp, /^\d{6,8}$/, `${label}: OTP must be zero-padded decimal text`);
}

function assertError(result, expectedStatus, label) {
	assert.equal(result.status, expectedStatus, `${label}: status`);
	assert.equal(result.base32, "", `${label}: error result must not expose Base32 output`);
	assert.equal(result.otp, "", `${label}: error result must not expose OTP output`);
}

/** Independent RFC 4648 Base32 encoder used only as a test oracle. */
function referenceBase32(input) {
	const bytes = input instanceof Uint8Array ? input : encoder.encode(input);
	let output = "";
	let buffer = 0;
	let bitCount = 0;

	for (const value of bytes) {
		buffer = (buffer << 8) | value;
		bitCount += 8;

		while (bitCount >= 5) {
			bitCount -= 5;
			const index = (buffer >> bitCount) & 0x1f;
			output += index < 26
				? String.fromCharCode(65 + index)
				: String.fromCharCode(50 + index - 26);
		}
	}

	if (bitCount > 0) {
		const index = (buffer << (5 - bitCount)) & 0x1f;
		output += index < 26
			? String.fromCharCode(65 + index)
			: String.fromCharCode(50 + index - 26);
	}

	while (output.length % 8 !== 0) output += "=";
	return output;
}

/** Independent RFC 6238 / RFC 4226 TOTP oracle backed by Node.js crypto. */
function referenceTotp(algorithm, secret, { time, timeStep = 30, digits = 6 }) {
	const counter = BigInt(Math.floor(time / timeStep));
	const message = Buffer.alloc(8);
	message.writeBigUInt64BE(counter);

	const digest = createHmac(algorithm, Buffer.from(secret))
		.update(message)
		.digest();
	const offset = digest[digest.length - 1] & 0x0f;
	const binary =
		((digest[offset] & 0x7f) << 24) |
		((digest[offset + 1] & 0xff) << 16) |
		((digest[offset + 2] & 0xff) << 8) |
		(digest[offset + 3] & 0xff);

	return String(binary % (10 ** digits)).padStart(digits, "0");
}

const implementations = [
	{
		name: "SHA-1",
		cryptoName: "sha1",
		secret: "12345678901234567890",
		base32: "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ",
		sync: processSHA1Sync,
		async: processSHA1,
		vectors: [
			{ time: 59, expected: "94287082" },
			{ time: 1111111109, expected: "07081804" },
			{ time: 1111111111, expected: "14050471" },
			{ time: 1234567890, expected: "89005924" },
			{ time: 2000000000, expected: "69279037" },
			{ time: 20000000000, expected: "65353130" },
		],
	},
	{
		name: "SHA-256",
		cryptoName: "sha256",
		secret: "12345678901234567890123456789012",
		base32: "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZA====",
		sync: processSHA256Sync,
		async: processSHA256,
		vectors: [
			{ time: 59, expected: "46119246" },
			{ time: 1111111109, expected: "68084774" },
			{ time: 1111111111, expected: "67062674" },
			{ time: 1234567890, expected: "91819424" },
			{ time: 2000000000, expected: "90698825" },
			{ time: 20000000000, expected: "77737706" },
		],
	},
	{
		name: "SHA-512",
		cryptoName: "sha512",
		secret: "1234567890123456789012345678901234567890123456789012345678901234",
		base32: "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNA=",
		sync: processSHA512Sync,
		async: processSHA512,
		vectors: [
			{ time: 59, expected: "90693936" },
			{ time: 1111111109, expected: "25091201" },
			{ time: 1111111111, expected: "99943326" },
			{ time: 1234567890, expected: "93441116" },
			{ time: 2000000000, expected: "38618901" },
			{ time: 20000000000, expected: "47863826" },
		],
	},
];

await init();

console.log("TOTP conformance tests");
console.log("Standards: RFC 4226 Appendix D, RFC 6238 Appendix B, RFC 4648 Sections 6 and 10");
console.log("Implementation limits: secret 1..64 bytes, timeStep > 0, digits 6..8\n");

await test("RFC 6238 Appendix B — all 18 SHA-1/SHA-256/SHA-512 vectors (sync + async)", async () => {
	for (const implementation of implementations) {
		for (const vector of implementation.vectors) {
			const options = { time: vector.time, timeStep: 30, digits: 8 };
			const label = `${implementation.name}, t=${vector.time}`;
			const syncResult = implementation.sync(implementation.secret, options);
			const asyncResult = await implementation.async(implementation.secret, options);

			assertSuccess(syncResult, vector.expected, implementation.base32, `${label}, sync`);
			assertSuccess(asyncResult, vector.expected, implementation.base32, `${label}, async`);
			assert.deepEqual(asyncResult, syncResult, `${label}: sync and async result equality`);
		}
	}
});

await test("RFC 4226 Appendix D — all 10 HOTP vectors via timeStep=1", async () => {
	// TOTP's moving factor is floor(unix_time / timeStep). With timeStep=1,
	// unix_time maps directly to the HOTP counter used in RFC 4226 Appendix D.
	const secret = "12345678901234567890";
	const vectors = [
		{ counter: 0, expected: "755224" },
		{ counter: 1, expected: "287082" },
		{ counter: 2, expected: "359152" },
		{ counter: 3, expected: "969429" },
		{ counter: 4, expected: "338314" },
		{ counter: 5, expected: "254676" },
		{ counter: 6, expected: "287922" },
		{ counter: 7, expected: "162583" },
		{ counter: 8, expected: "399871" },
		{ counter: 9, expected: "520489" },
	];

	for (const vector of vectors) {
		const options = { time: vector.counter, timeStep: 1, digits: 6 };
		const syncResult = processSHA1Sync(secret, options);
		const asyncResult = await processSHA1(secret, options);
		const expectedBase32 = referenceBase32(secret);

		assertSuccess(syncResult, vector.expected, expectedBase32, `HOTP counter=${vector.counter}, sync`);
		assertSuccess(asyncResult, vector.expected, expectedBase32, `HOTP counter=${vector.counter}, async`);
	}
});

await test("RFC 4648 Section 10 — published Base32 test vectors", async () => {
	const vectors = [
		{ input: "f", expected: "MY======" },
		{ input: "fo", expected: "MZXQ====" },
		{ input: "foo", expected: "MZXW6===" },
		{ input: "foob", expected: "MZXW6YQ=" },
		{ input: "fooba", expected: "MZXW6YTB" },
		{ input: "foobar", expected: "MZXW6YTBOI======" },
	];

	for (const vector of vectors) {
		const result = processSHA1Sync(vector.input, { time: 59, digits: 6 });
		assert.equal(result.status, STATUS.OK, `Base32 input ${JSON.stringify(vector.input)}: status`);
		assert.equal(result.base32, vector.expected, `Base32 input ${JSON.stringify(vector.input)}`);
		assert.equal(result.base32, referenceBase32(vector.input), "Base32 must match independent oracle");
	}
});

await test("Base32 output length/padding — every supported secret length (1..64 bytes)", async () => {
	for (let length = 1; length <= 64; length++) {
		const secret = Uint8Array.from(
			{ length },
			(_, index) => (length * 29 + index * 131 + 17) & 0xff,
		);
		const expected = referenceBase32(secret);

		for (const implementation of implementations) {
			const result = implementation.sync(secret, { time: 59, digits: 6 });
			assert.equal(result.status, STATUS.OK, `${implementation.name}, secret length ${length}: status`);
			assert.equal(result.base32, expected, `${implementation.name}, secret length ${length}: Base32`);
			assert.equal(result.base32.length, Math.ceil(length / 5) * 8,
				`${implementation.name}, secret length ${length}: padded output length`);
		}
	}
});

await test("String and Uint8Array inputs — identical UTF-8 byte semantics", async () => {
	const secret = "TOTP café";
	const secretBytes = encoder.encode(secret);

	for (const implementation of implementations) {
		const options = { time: 1234567890, timeStep: 30, digits: 8 };
		const stringResult = implementation.sync(secret, options);
		const bytesResult = implementation.sync(secretBytes, options);
		const asyncBytesResult = await implementation.async(secretBytes, options);

		assert.deepEqual(bytesResult, stringResult, `${implementation.name}: string/bytes sync equality`);
		assert.deepEqual(asyncBytesResult, stringResult, `${implementation.name}: string/bytes async equality`);
		assert.equal(stringResult.base32, referenceBase32(secretBytes),
			`${implementation.name}: UTF-8 Base32 must match independent oracle`);
	}
});

await test("Differential TOTP — Node.js crypto reference across hashes, keys, times, steps and digits", async () => {
	const secretLengths = [1, 2, 4, 5, 19, 20, 31, 32, 63, 64];
	const optionCases = [
		{ time: 0, timeStep: 30, digits: 6 },
		{ time: 1, timeStep: 30, digits: 7 },
		{ time: 29, timeStep: 30, digits: 8 },
		{ time: 30, timeStep: 30, digits: 6 },
		{ time: 59, timeStep: 30, digits: 7 },
		{ time: 1234567890, timeStep: 60, digits: 8 },
		{ time: 20000000000, timeStep: 30, digits: 6 },
		{ time: 0x1_0000_0000 + 123, timeStep: 1, digits: 8 },
		{ time: Number.MAX_SAFE_INTEGER, timeStep: 1, digits: 6 },
	];

	for (const implementation of implementations) {
		for (const length of secretLengths) {
			const secret = Uint8Array.from(
				{ length },
				(_, index) => (length * 17 + index * 73 + 0xa5) & 0xff,
			);

			for (const options of optionCases) {
				const expectedOtp = referenceTotp(implementation.cryptoName, secret, options);
				const expectedBase32 = referenceBase32(secret);
				const label = `${implementation.name}, key=${length}, t=${options.time}, step=${options.timeStep}, digits=${options.digits}`;
				const syncResult = implementation.sync(secret, options);
				const asyncResult = await implementation.async(secret, options);

				assertSuccess(syncResult, expectedOtp, expectedBase32, `${label}, sync`);
				assertSuccess(asyncResult, expectedOtp, expectedBase32, `${label}, async`);
			}
		}
	}
});

await test("Default options — current-time fallback, 30-second step and 6 digits", async () => {
	const originalNow = Date.now;
	Date.now = () => 59_000;

	try {
		for (const implementation of implementations) {
			const expectedOtp = referenceTotp(
				implementation.cryptoName,
				encoder.encode(implementation.secret),
				{ time: 59, timeStep: 30, digits: 6 },
			);
			const syncResult = implementation.sync(implementation.secret);
			const asyncResult = await implementation.async(implementation.secret);

			assertSuccess(syncResult, expectedOtp, implementation.base32, `${implementation.name}: default sync options`);
			assertSuccess(asyncResult, expectedOtp, implementation.base32, `${implementation.name}: default async options`);
		} 
	} finally {
		Date.now = originalNow;
	}
});

await test("Error contract — invalid secret lengths return status 1", async () => {
	const invalidSecrets = [
		{ name: "empty Uint8Array", value: new Uint8Array(0) },
		{ name: "65-byte Uint8Array", value: new Uint8Array(65) },
		{ name: "65-byte ASCII string", value: "A".repeat(65) },
	];

	for (const implementation of implementations) {
		for (const invalid of invalidSecrets) {
			const syncResult = implementation.sync(invalid.value, { time: 59, digits: 6 });
			const asyncResult = await implementation.async(invalid.value, { time: 59, digits: 6 });
			assertError(syncResult, STATUS.INVALID_LENGTH, `${implementation.name}, ${invalid.name}, sync`);
			assertError(asyncResult, STATUS.INVALID_LENGTH, `${implementation.name}, ${invalid.name}, async`);
		}
	}
});

await test("Error contract — zero timeStep and digits outside 6..8 return status 2", async () => {
	const invalidOptions = [
		{ name: "zero timeStep", options: { time: 59, timeStep: 0, digits: 6 } },
		{ name: "digits below minimum", options: { time: 59, timeStep: 30, digits: 5 } },
		{ name: "digits above maximum", options: { time: 59, timeStep: 30, digits: 9 } },
	];

	for (const implementation of implementations) {
		for (const invalid of invalidOptions) {
			const syncResult = implementation.sync("12345678901234567890", invalid.options);
			const asyncResult = await implementation.async("12345678901234567890", invalid.options);
			assertError(syncResult, STATUS.INVALID_PARAMETER,
				`${implementation.name}, ${invalid.name}, sync`);
			assertError(asyncResult, STATUS.INVALID_PARAMETER,
				`${implementation.name}, ${invalid.name}, async`);
		}
	}
});

console.log("\nTest summary");
console.log(`  Passed groups : ${counters.passed}`);
console.log(`  Failed groups : ${counters.failed}`);
console.log(`  Assertions    : ${counters.assertions}`);
console.log("  RFC 4226      : 10 HOTP vectors (SHA-1, sync + async; timeStep=1)");
console.log(`  RFC 6238      : ${implementations.reduce((sum, item) => sum + item.vectors.length, 0)} TOTP vectors (all hashes, sync + async)`);
console.log("  RFC 4648      : 6 published Base32 vectors + byte-length/padding boundaries 1..64");

if (counters.failed > 0) {
	process.exitCode = 1;
} else {
	console.log("  Result        : PASS");
}
