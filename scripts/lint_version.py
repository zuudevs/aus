from pathlib import Path
import re

CPP_TOTP_LIB_VERSION_PATH = Path.cwd() / 'libs' / 'totp' / '.version'
JS_TOTP_LIB_VERSION_PATH = Path.cwd() / 'libs' / 'totp' / 'bindings' / 'js' / 'package.json'

PROJECT_VERSION = re.compile(r'0.1.0')
CPP_TOTP_LIB_VERSION = re.compile(r'20261221')
JS_TOTP_LIB_VERSION = re.compile(r'0.1.0')

CHECKS = {
	Path.cwd() / 'CMakeLists.txt' : PROJECT_VERSION,
	Path.cwd() / 'vcpkg.json' : PROJECT_VERSION, 
	CPP_TOTP_LIB_VERSION_PATH : CPP_TOTP_LIB_VERSION,
	JS_TOTP_LIB_VERSION_PATH : JS_TOTP_LIB_VERSION,
}

def main() -> int:
	errors = []

	for path, check in CHECKS.items():
		if not check.findall(path.read_text(encoding='utf-8')):
			errors.append(path)

	if errors:
		for error in errors:
			print(f'[ERROR] {error}')

	return 1 if errors else 0

if __name__ == '__main__':
	raise SystemExit(main())