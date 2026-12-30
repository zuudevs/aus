import json
from pathlib import Path
import sys
from urllib3 import PoolManager

HEADERS = { 'User-Agent': 'Mozilla/5.0 (Linux; Android 16; Pixel 10) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/159.0.0.0 Mobile Safari/537.36' }
FONTS_URL = 'https://fonts.google.com/download/list?family=Alata%2CInstrument%20Sans%2CSpline%20Sans%20Mono'

FONTS_DIR = Path(__file__).resolve().parents[1] / 'assets' / 'fonts'

HTTP = PoolManager()

def fetch_url_bytes(url: str) -> tuple[int, bytes | None]:
	res = HTTP.request('GET', url, headers=HEADERS)
	res.release_conn()

	return (res.status, res.data) if res.status == 200 and res.data is not None else (res.status, None)

def main() -> int:
	status, data = fetch_url_bytes(FONTS_URL)

	if status != 200 or data is None:
		return 1

	lines = data.decode().splitlines()
	if len(lines) < 2:
		return 1

	response_data: dict = json.loads('\n'.join(lines[1:]))
	errors = []

	manifest: dict | None = response_data.get('manifest')
	if not manifest:
		return 1

	fileRefs = manifest.get('fileRefs')
	if not fileRefs:
		return 1

	FONTS_DIR.mkdir(parents=True, exist_ok=True)

	for fileRef in fileRefs:
		filename = fileRef.get('filename', '')
		url = fileRef.get('url', '')
		out = Path(filename)

		if out.parent.name != 'static' and out.parent.name != 'Alata':
			continue

		status, font_data = fetch_url_bytes(url)

		if status != 200 or font_data is None:
			errors.append(filename)
			continue

		with open(FONTS_DIR / out.name, 'wb') as fp:
			fp.write(font_data)

		print(f'[+] {filename}')

	if errors:
		for error in errors:
			print(f'[-] {error}', file=sys.stderr)

	return 1 if errors else 0

if __name__ == '__main__':
	raise SystemExit(main())