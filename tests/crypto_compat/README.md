# Crypto compatibility checks (host)

Host-side checks for the JWE vault dependency set (cjose + Jansson
vendored source, OpenSSL). The format itself — `moodboost.jwe`,
PBES2-HS512+A256KW, A256GCM, PBKDF2 600k default / 300k..1M accepted,
zlib-compressed JSON payload — is proven by the QtTest interop suite
in `tests/interop/` (built by the `linux-host-tests` preset against
the real `mb_vault`/`mb_data`), not by reimplementing it here.

What lives here:

- `check_dep_pins.py` — pins in `cmake/MoodboostDependencies.cmake`
  vs vendored version stamps (OpenSSL 3.5.10, cjose 1.0.0, Jansson
  2.14), the exact `third_party/` set, and 16 KB LOAD alignment of
  the shipped arm64 OpenSSL `.so` files. Runs anywhere with python3;
  CI runs it in the architecture job, and ctest registers it as
  `dep_pins_py`. Negative test: `--pin openssl=9.9.9` must exit 1.

These are **host** checks: they prove pins/format compatibility, not
device behaviour. Device gates (Qt TLS dlopen of
`libssl_3.so`/`libcrypto_3.so`, vault create/unlock on hardware,
16 KB-page device load) remain CI/device checks.
