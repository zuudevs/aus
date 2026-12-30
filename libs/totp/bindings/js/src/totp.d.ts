/** SemVer of the bundled TOTP core (`libs/totp/VERSION`). */
export const TOTP_CORE_VERSION: string;

/** C ABI version of the bundled TOTP core (`libs/totp/ABI_VERSION`). */
export const TOTP_ABI_VERSION: number;

export interface TOTPOptions {
	/** Unix timestamp in seconds (default: current time). */
	time?: number;
	/** Time step period in seconds (default: 30). */
	timeStep?: number;
	/** Number of OTP digits, 6..8 (default: 6). */
	digits?: 6 | 7 | 8;
}

/**
 * Status codes returned by the WASM `TOTPSlot` contract:
 * - `0`: OK
 * - `1`: Invalid secret length (must be 1..64 bytes)
 * - `2`: Invalid parameter (timeStep == 0 or digits outside 6..8)
 */
export type TOTPStatus = 0 | 1 | 2;

export interface TOTPResult {
	/** Padded RFC 4648 Base32 encoded secret (empty on error). */
	base32: string;
	/** Zero-padded ASCII OTP digits (empty on error). */
	otp: string;
	/** Execution status code (`0` = OK). */
	status: TOTPStatus;
}

export type TOTPSecret = Uint8Array | string;

/**
 * Explicitly initializes the WASM module so sync APIs can be called.
 */
export function init(): Promise<void>;

/**
 * Synchronous SHA-1 API (requires `await init()` once before calling).
 */
export function processSHA1Sync(secret: TOTPSecret, opts?: TOTPOptions): TOTPResult;

/**
 * Async SHA-1 convenience API (auto-loads WASM on first call).
 */
export function processSHA1(secret: TOTPSecret, opts?: TOTPOptions): Promise<TOTPResult>;

/**
 * Synchronous SHA-256 API (requires `await init()` once before calling).
 */
export function processSHA256Sync(secret: TOTPSecret, opts?: TOTPOptions): TOTPResult;

/**
 * Async SHA-256 convenience API (auto-loads WASM on first call).
 */
export function processSHA256(secret: TOTPSecret, opts?: TOTPOptions): Promise<TOTPResult>;

/**
 * Synchronous SHA-512 API (requires `await init()` once before calling).
 */
export function processSHA512Sync(secret: TOTPSecret, opts?: TOTPOptions): TOTPResult;

/**
 * Async SHA-512 convenience API (auto-loads WASM on first call).
 */
export function processSHA512(secret: TOTPSecret, opts?: TOTPOptions): Promise<TOTPResult>;