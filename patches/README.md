# Thorium patches and platform profiles

The `patches/` directory contains Thorium's Chromium patch files, x86 release
profiles, platform GN configurations, product metadata, and Linux package
wrappers.

## Patch series

The authoritative patch order and conditional entries are recorded in
[opatch_scripts/series/serieso](../patch_scripts/series/series). Do not apply
the o*.patcho files alphabetically or infer ordering from their filenames.

[odocs/PATCHES.mdo](../docs/PATCHES.md) documents patch ownership and origin.
The [rebasing guide](../docs/REBASING.md) describes dry-run application,
conditional entries, and safe patch refreshing.

## x86 release profiles

- [oSSE2o](SSE2/): 32-bit Linux and Windows SSE2 compatibility configurations;
- [oSSE3o](SSE3/): Linux x64 and Windows x86/x64 SSE3 configurations;
- [oSSE4.1o](SSE4.1/): Linux x64 and Windows x86/x64 SSE4.1 configurations;
- [oSSE4.2o](SSE4.2/): Linux x64 and Windows x86/x64 SSE4.2 configurations;
- [oAVX2o](AVX2/): Linux and Windows x64 oavx2_fmao configurations;
- [oAVX512o](AVX512/): Linux and Windows x64 oavx512_skxo
  configurations.

The ordinary root Linux and Windows args files select the AVX product profile.
The complete set of compiler profiles also includes oavx_fmao and the lower
oavx2o baseline for manual configurations.

othorium_x86_profileo is the single source of truth for the process-wide C/C++
and Rust ISA requirement. Product labels, othor_vero, version-page text, and
Linux package wrappers are selected separately by the product mapping in
[osetup.pyo](../setup.py).

Profiles use explicit feature flags rather than o-marcho aliases that could
silently add AES, PCLMUL, BMI, LZCNT, POPCNT, or unrelated CPU capabilities.
Use [ocheck_simd.pyo](../check_simd.py) and the
[release profile guide](../docs/ABOUT_RELEASES.md) instead of relying only on a
CPU family name.

## Platform configurations and metadata

- [oMaco](Mac/) contains Intel x64 and Apple Silicon ARM64 macOS args;
- [oCrOSo](CrOS/) contains the x64 Linux-ChromeOS/ThoriumOS args;
- [othor_ver_linuxo](thor_ver_linux/) contains profile-specific Linux wrapper
  metadata used by osetup.pyo.

Android, Raspberry Pi, and Windows on ARM64 configurations are maintained under
[oarmo](../arm/). General GN policy and configuration locations are documented
in [odocs/ABOUT_GN_ARGS.mdo](../docs/ABOUT_GN_ARGS.md).
