import { TOTP_ABI_VERSION, TOTP_CORE_VERSION } from "./version.js";

export { TOTP_ABI_VERSION, TOTP_CORE_VERSION };

/** @brief Byte layout constants matching `struct TOTPSlot` (184 bytes) in `totp.cpp`. */
const SLOT_RAW_SECRET_OFFSET = 0;
const SLOT_RAW_SECRET_SIZE   = 64;
const SLOT_B32_OUT_OFFSET    = 64;
const SLOT_OTP_OUT_OFFSET    = 168;
const SLOT_B32_LEN_OFFSET    = 176;
const SLOT_STATUS_OFFSET     = 180;

const STATUS_OK = 0;

class TOTP {
	/**
	 * @param {WebAssembly.Exports} exports
	 */
	constructor(exports) {
		this._exports = exports;
		this._memory  = exports.memory;
		this._ptrRaw  = exports.GetLinearMemoryPtr();
		this._sizeRaw = exports.GetLinearMemorySize();
		this._is64    = typeof this._ptrRaw === "bigint";
		this._ptr     = Number(this._ptrRaw);
		this._size    = Number(this._sizeRaw);

		// Cache view sekali saja (aman selama linear memory tidak di-grow)
		this._mem     = new Uint8Array(this._memory.buffer, this._ptr, this._size);
		this._view    = new DataView(this._memory.buffer, this._ptr, this._size);
		this._inView  = this._mem.subarray(SLOT_RAW_SECRET_OFFSET, SLOT_RAW_SECRET_SIZE);

		this._encoder = new TextEncoder();
		this._decoder = new TextDecoder("ascii");
	}

	/**
	 * @param {number} n
	 * @returns {number | bigint}
	 */
	_toSize(n) {
		return this._is64 ? BigInt(n) : n;
	}

	/**
	 * Executes a single-pass Base32 + TOTP export against `TOTPSlot`.
	 *
	 * @param {Function} exportFn       WASM export (`ProcessTOTP_SHA1`, `ProcessTOTP_SHA256`, or `ProcessTOTP_SHA512`).
	 * @param {Uint8Array | string} secret Raw secret bytes (1..64 bytes).
	 * @param {object} [opts]
	 * @param {number} [opts.time]      Unix timestamp in seconds (default: now).
	 * @param {number} [opts.timeStep]  Time step period in seconds (default: 30).
	 * @param {number} [opts.digits]    Number of OTP digits, 6..8 (default: 6).
	 * @returns {{ base32: string, otp: string, status: number }}
	 */
	_process(exportFn, secret, { time, timeStep = 30, digits = 6 } = {}) {
		let secretLen = 0;

		if (typeof secret === "string") {
			const { read, written } = this._encoder.encodeInto(secret, this._inView);
			secretLen = read < secret.length ? SLOT_RAW_SECRET_SIZE + 1 : written;
		} else {
			secretLen = secret.length;
			if (secretLen > 0 && secretLen <= SLOT_RAW_SECRET_SIZE) {
				this._mem.set(secret, SLOT_RAW_SECRET_OFFSET);
			}
		}

		const unixSec = BigInt(time ?? Math.floor(Date.now() / 1000));

		exportFn(
			this._ptrRaw,
			this._toSize(secretLen),
			unixSec,
			timeStep,
			digits
		);

		const status = this._view.getUint32(SLOT_STATUS_OFFSET, true);
		if (status !== STATUS_OK) {
			return { base32: "", otp: "", status };
		}

		const b32Len = this._view.getUint32(SLOT_B32_LEN_OFFSET, true);
		const base32 = this._decoder.decode(
			this._mem.subarray(SLOT_B32_OUT_OFFSET, SLOT_B32_OUT_OFFSET + b32Len)
		);
		const otp = this._decoder.decode(
			this._mem.subarray(SLOT_OTP_OUT_OFFSET, SLOT_OTP_OUT_OFFSET + digits)
		);

		return { base32, otp, status };
	}

	/**
	 * Single-pass Base32 encoding and TOTP-SHA1 generation.
	 *
	 * @param {Uint8Array | string} secret Raw secret bytes (1..64 bytes).
	 * @param {object} [opts]
	 * @param {number} [opts.time]      Unix timestamp in seconds (default: now).
	 * @param {number} [opts.timeStep]  Time step period in seconds (default: 30).
	 * @param {number} [opts.digits]    Number of OTP digits, 6..8 (default: 6).
	 * @returns {{ base32: string, otp: string, status: number }}
	 */
	processSHA1(secret, opts) {
		return this._process(this._exports.ProcessTOTP_SHA1, secret, opts);
	}

	/**
	 * Single-pass Base32 encoding and TOTP-SHA256 generation.
	 *
	 * @param {Uint8Array | string} secret Raw secret bytes (1..64 bytes).
	 * @param {object} [opts]
	 * @param {number} [opts.time]      Unix timestamp in seconds (default: now).
	 * @param {number} [opts.timeStep]  Time step period in seconds (default: 30).
	 * @param {number} [opts.digits]    Number of OTP digits, 6..8 (default: 6).
	 * @returns {{ base32: string, otp: string, status: number }}
	 */
	processSHA256(secret, opts) {
		return this._process(this._exports.ProcessTOTP_SHA256, secret, opts);
	}

	/**
	 * Single-pass Base32 encoding and TOTP-SHA512 generation.
	 *
	 * @param {Uint8Array | string} secret Raw secret bytes (1..64 bytes).
	 * @param {object} [opts]
	 * @param {number} [opts.time]      Unix timestamp in seconds (default: now).
	 * @param {number} [opts.timeStep]  Time step period in seconds (default: 30).
	 * @param {number} [opts.digits]    Number of OTP digits, 6..8 (default: 6).
	 * @returns {{ base32: string, otp: string, status: number }}
	 */
	processSHA512(secret, opts) {
		return this._process(this._exports.ProcessTOTP_SHA512, secret, opts);
	}
}

/** @type {Promise<TOTP> | null} */
let instancePromise = null;

/** @type {TOTP | null} */
let cachedInstance = null;

/**
 * Loads `totp.wasm` once (singleton) for both Node.js and Browser.
 * @returns {Promise<TOTP>}
 */
function getInstance() {
	if (!instancePromise) {
		instancePromise = (async () => {
			const wasmUrl = new URL("./wasm/totp.wasm", import.meta.url);
			let bytes;

			if (typeof process !== "undefined" && process.versions?.node) {
				const { readFile } = await import("node:fs/promises");
				bytes = await readFile(wasmUrl);
			} else {
				const res = await fetch(wasmUrl);
				bytes = await res.arrayBuffer();
			}

			const { instance } = await WebAssembly.instantiate(bytes, {});
			cachedInstance = new TOTP(instance.exports);
			return cachedInstance;
		})();
	}
	return instancePromise;
}

/**
 * Explicitly initializes the WASM module so sync APIs can be called.
 * @returns {Promise<void>}
 */
export async function init() {
	await getInstance();
}

/**
 * Synchronous SHA-1 API (requires `await init()` once before calling).
 */
export function processSHA1Sync(secret, opts) {
	if (!cachedInstance) {
		throw new Error("TOTP not initialized. Call `await init()` first.");
	}
	return cachedInstance.processSHA1(secret, opts);
}

/**
 * Async SHA-1 convenience API (auto-loads WASM on first call).
 */
export async function processSHA1(secret, opts) {
	const totp = await getInstance();
	return totp.processSHA1(secret, opts);
}

/**
 * Synchronous SHA-256 API (requires `await init()` once before calling).
 */
export function processSHA256Sync(secret, opts) {
	if (!cachedInstance) {
		throw new Error("TOTP not initialized. Call `await init()` first.");
	}
	return cachedInstance.processSHA256(secret, opts);
}

/**
 * Async SHA-256 convenience API (auto-loads WASM on first call).
 */
export async function processSHA256(secret, opts) {
	const totp = await getInstance();
	return totp.processSHA256(secret, opts);
}

/**
 * Synchronous SHA-512 API (requires `await init()` once before calling).
 */
export function processSHA512Sync(secret, opts) {
	if (!cachedInstance) {
		throw new Error("TOTP not initialized. Call `await init()` first.");
	}
	return cachedInstance.processSHA512(secret, opts);
}

/**
 * Async SHA-512 convenience API (auto-loads WASM on first call).
 */
export async function processSHA512(secret, opts) {
	const totp = await getInstance();
	return totp.processSHA512(secret, opts);
}