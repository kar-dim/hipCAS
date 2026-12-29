# Third-party licenses

hipCAS ships or adapts components from other projects. Each one stays under its own license, the full texts are
in this folder and in the `licenses` folder of every build output.

AMD, FidelityFX, Radeon and ROCm are trademarks of Advanced Micro Devices, Inc.
NVIDIA and CUDA are trademarks or registered trademarks of NVIDIA Corporation.
Microsoft and Windows are trademarks of the Microsoft group of companies.
Qt is a trademark of The Qt Company Ltd.

hipCAS is an independent project and is not affiliated with, sponsored or endorsed by these companies.

| Component | Version | License | Files |
|---|---|---|---|
| Qt (Core, GUI, Widgets, SVG, imageformats, dynamically linked) | 6.12.0 | LGPLv3, third-party components retain their own licenses | `QT_NOTICE.md`, `QT_LICENSE_LGPLv3.txt`, `QT_LICENSE_GPLv3.txt`, `QT_THIRD_PARTY_NOTICES.txt` |
| libjpeg-turbo (`jpeg62.dll`) | 3.1.90 | IJG License, Modified 3-clause BSD, zlib | `LIBJPEG_TURBO_LICENSE.md`, `LIBJPEG_TURBO_README.ijg` |
| libpng (`libpng16.dll`) | 1.6.43 | PNG Reference Library License v2 | `LIBPNG_LICENSE.txt` |
| zlib-ng (`zlib1.dll`) | zlib 1.3.1 compat | zlib License | `ZLIB_NG_LICENSE.txt` |
| Titillium Web font (embedded) | | SIL Open Font License 1.1 | `TITILLIUM_WEB_OFL.txt` |
| AMD ROCm / HIP runtime (`amdhip64_7.dll`, `amd_comgr_3.dll`) and FSR 1.0 algorithm (`ffx_fsr1.h`) | ROCm 7.2 / FSR 1.0 | MIT | `ROCM_HIP_LICENSE.txt` |
| NVIDIA CUDA runtime (`cudart_static.lib`, statically linked in `hipCAS-CUDA.dll`) | 13.5 | CUDA Toolkit EULA (runtime listed in Attachment A) | `CUDA_EULA.txt` |
| Microsoft Visual C++ Runtime | MSVC 14.x | Microsoft Visual Studio redistribution terms | |

This software is based in part on the work of the Independent JPEG Group.
