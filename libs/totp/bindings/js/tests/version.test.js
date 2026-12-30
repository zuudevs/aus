import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import test from "node:test";

import { TOTP_ABI_VERSION, TOTP_CORE_VERSION } from "../src/totp.js";

test("package version is locked to the TOTP core version", async () => {
	const packageJson = JSON.parse(
		await readFile(new URL("../package.json", import.meta.url), "utf8"),
	);
	assert.equal(packageJson.version, TOTP_CORE_VERSION);
});

test("core version and ABI version are well-formed", () => {
	assert.match(TOTP_CORE_VERSION, /^\d+\.\d+\.\d+$/);
	assert.ok(Number.isInteger(TOTP_ABI_VERSION) && TOTP_ABI_VERSION >= 1);
});
