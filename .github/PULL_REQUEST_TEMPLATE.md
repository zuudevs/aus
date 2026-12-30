## Summary

<!-- What changed and why. Link related issues with "Closes #123". -->

## Area

<!-- Check all that apply. -->

- [ ] TOTP core / `@zuudevs/totp`
- [ ] Desktop app
- [ ] Build / packaging / CI
- [ ] Design tokens / assets / tooling
- [ ] Documentation

## Acceptance matrix

<!-- List affected IDs from docs/release/acceptance-matrix.md, or "None". -->

## Verification

<!-- Paste the commands run and their results. -->

- [ ] `python tools/version/check.py`
- [ ] `python -m unittest discover -s tools -t . -p "test_*.py"`
- [ ] Relevant workflow preset(s): TOTP native/wasm Debug/Release and/or desktop Debug/Release
- [ ] JS tests (`node --test tests/totp.test.js tests/version.test.js`) when TOTP changed
- [ ] `format_check` and `tidy` when C++ changed
- [ ] Generated files are not staged (`TOTP.wasm`, `totp.wasm`, `version.js`, `version.hpp`, token outputs, build outputs)

## Release notes / known issues

<!-- Required if this PR changes behaviour or defers a Major item. Note severity gates. -->

- Blocker present: yes/no
- Critical items fixed or waived (link waiver): yes/no/n/a
- Deferred Major items listed as known issues: yes/no/n/a

## Performance

<!-- If this PR claims a performance change, include before/after measurements per docs/performance.md.
     Otherwise write "No performance claim". -->
