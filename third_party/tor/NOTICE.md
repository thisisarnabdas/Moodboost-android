# Bundled Tor library

`libtor.so` (arm64-v8a, ~7.5 MB) is extracted **unmodified** from the
official Guardian Project release `info.guardianproject:tor-android:0.4.9.18.1`
(Maven Central), which bundles the Tor daemon (BSD-3-Clause, Tor Project)
built as a shared library for Android. It is loaded in-process at runtime
(`dlopen` + `tor_main` on a thread, see `src/TorChat.cpp`) because Android
does not allow executing extracted binaries from app storage. Only system
libraries are required (`libm`, `liblog`, `libdl`, `libc`).

SHA-256 (libtor.so): `2b75a5d76ee5baa739c1cf507252ce04f81d39fb3128117cf02e3c110598378e`

Source: https://repo1.maven.org/maven2/info/guardianproject/tor-android/0.4.9.18.1/tor-android-0.4.9.18.1.aar
Upstream Tor: https://www.torproject.org/
