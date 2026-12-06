# Third-Party Notices

This repository distributes only original project source code, clean-room build tools, and clean-room runtime host/plugin binaries in release archives. Players supply their own matching Steam installation of Dirt Town and any required vendor runtime DLLs locally.

## Target Game

- **Dirt Town** — Steam App `5275590`, Build `27140130` (`dirttown.exe` SHA-256 `2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee`).
- Stock `dirttown.exe` is never modified on disk by `v0.2.0+`.
- See `THIRD-PARTY-LICENSES.md` inside your local Dirt Town Steam installation for the game's own third-party notices.

## User-Supplied Runtime Dependencies (Not Redistributed, Not Downloaded)

| Component | Upstream Source | Qualified File | Expected SHA-256 |
|---|---|---|---|
| NVIDIA DLSS & DLAA | [NVIDIA DLSS 310.9.16 (Windows x64)](https://github.com/NVIDIA/DLSS/tree/9981c6350dc5/lib/Windows_x86_64/rel) | `nvngx_dlss.dll` | `d00b5b0ab29c3ca101b70c3a5ecb3a01b7ef33766a3383a28a18623083e6123e` |

NVIDIA's DLSS SDK license prohibits standalone redistribution of `nvngx_dlss.dll`. Neither the loader nor the DLSS plugin downloads this file over the internet; players obtain it directly from NVIDIA's repository and the loader verifies the local file by SHA-256 before copying it beside `dirttown.exe`.

## Bundled Portable Windows Runtime (Windows x64 Portable ZIP Only)

The portable Windows x64 archive (`dirt-town-native-mod-loader-*-windows-x64.zip`) bundles a trimmed, hash-verified standalone Windows CPython runtime (no LGPLv3 libraries and no nested archives) pinned in [windows-runtime.lock.json](windows-runtime.lock.json):

- **CPython 3.12.16 (`python-build-standalone`, release `20261201`)** — Python Software Foundation License v2 (`PSF-2.0`), Tcl/Tk License (bundled `tkinter` GUI), OpenSSL / Apache-2.0 (`libcrypto-3-x64.dll`), zlib License, and Microsoft Visual C++ Runtime DLLs (`vcruntime140.dll`, `vcruntime140_1.dll`). Full upstream license text is shipped in `LICENSES/PYTHON-LICENSE.txt` inside the Windows portable ZIP.

## Build & Optional UI Tools (Not Redistributed)

- **Clang / LLVM & LLD (`clang`, `clang++`, `lld-link`, `llvm-dlltool`)** — used to build freestanding Win64 `version.dll` and `dlss.dll` directly from clean-room sources with zero Windows SDK and zero stock game files.
- **Microsoft DirectX Shader Compiler (DXC) v1.10.2611** ([GitHub releases](https://github.com/microsoft/DirectXShaderCompiler/releases/tag/v1.10.2611)) — used when rebuilding motion-vector DXIL 6.2 shaders from `mods/dlss/src/*.hlsl`.
- **Python 3.10+ (`tkinter` stdlib) and optional PySide6 (LGPL-3.0)** — used locally when running from source or the lightweight Linux/cross-platform archive.
