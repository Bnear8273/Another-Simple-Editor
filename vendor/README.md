# Bundled syntax highlighting dependencies

- TextMateLib: https://github.com/jbltx/TextMateLib, commit
  `a2e6f56b125ad37b3c93414fc9a04adc8c4215da`, MIT license; see
  `textmate/LICENSE`. Only the native source is used.
- Oniguruma: TextMateLib's pinned submodule, commit
  `f95747b462de672b6f8dbdeb478245ddf061ca53`; see `oniguruma/COPYING`.
- RapidJSON: TextMateLib's pinned submodule, commit
  `24b5e7a8b27f42fa16b96fc70aade9106cf7102f`; see `rapidjson/LICENSE`.

The C/C++ grammar files and themes under `assets/` come from the local
Microsoft VS Code source tree. Their license and C/C++ grammar attribution
are included alongside the files. Combined themes resolve the original VS Code
`include` chain and preserve the inherited token rules in order.
