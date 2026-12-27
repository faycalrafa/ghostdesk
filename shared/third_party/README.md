# Third-party libraries

Unchanged upstream sources, except the `cap-exception: ported upstream` first line in files over 500 lines.
All licences go with AGPL-3.0-only. Built by `shared/CMakeLists.txt` into the static library `lo_reach`.

| Name | Version | Address | Licence | SHA-256 of the archive |
|---|---|---|---|---|
| Monocypher | 4.0.3 | https://github.com/LoupVaillant/Monocypher/archive/refs/tags/4.0.3.tar.gz | BSD-2-Clause or CC0-1.0 (`monocypher/LICENCE.md`) | `a7cbae546fbdc489bca632c3747e1ceb8ca3d4bd39e2706a0916f28ccd280e50` |
| KCP | 2.1.1 | https://github.com/skywind3000/kcp/archive/refs/tags/2.1.1.tar.gz | MIT (`kcp/LICENSE`) | `54d3c80928d206529f67cba6f96f2c98007182b46e3112819b200d914f96e425` |
| libsecp256k1 | 0.8.0 | https://github.com/bitcoin-core/secp256k1/archive/refs/tags/v0.8.0.tar.gz | MIT (`secp256k1/COPYING`) | `eb52b0e9239dff7dc26be5f9623567141b8720ec47da29eb3c1e0a660d17c8bb` |

## Fetched by Gradle (Android)

| Name | Version | Address | Licence | SHA-256 of the archive |
|---|---|---|---|---|
| ZXing core | 3.6.0 | https://repo1.maven.org/maven2/com/google/zxing/core/3.6.0/core-3.6.0.jar | Apache-2.0 | `79f35eddfe9d72b3a0c84324a712d6fd4c14263e34cff15cb2ab1f3fad6e5392` |
| WebRTC (webrtc-sdk/android) | 150.7871.10 | https://repo1.maven.org/maven2/io/github/webrtc-sdk/android/150.7871.10/android-150.7871.10.aar | BSD-3-Clause (WebRTC), MIT (build) | `a7fce0bd117e52e7dcf5f89a8a706ff4b7c03fb54f496fb404a03f87b215e343` |

## What is left out

libsecp256k1: only `src/`, `include/`, `CMakeLists.txt` and `COPYING` are kept, without tests, benchmarks and
test vectors. Its `CMakeLists.txt` is kept for reference and is not run: `shared/CMakeLists.txt` compiles the
three source files with the modules `extrakeys` and `schnorrsig` on and all others off.
