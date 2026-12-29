# hipCAS

<p align="center">
  <img src="docs/amd_fidelityfx.png" alt="AMD FidelityFX Contrast Adaptive Sharpening" />
</p>

hipCAS is a Windows application that sharpens and upscales images on the GPU. It uses the two filters of **AMD FidelityFX Super Resolution 1.0** (FSR 1.0): **EASU** for upscaling and **RCAS** for sharpening.

The GPU code is written once in **HIP** and is compiled for both AMD GPUs (ROCm) and NVIDIA GPUs (CUDA). The application is written in Qt.

# Overview

- **Sharpening (RCAS)**: Finds how much every pixel can be sharpened without clipping. `Denoise` sharpens noisy areas less.
- **Upscaling (EASU)**: `1.25x`, `1.5x` or `2.0x`. The filter reads 12 pixels and follows the direction of the edges. The upscaled image is then sharpened with RCAS.
- **Radius**: `1 px` is the original RCAS. `2-4 px` uses the average of more pixels in each direction, which helps with slightly blurred 4K photos.
- **Transparent images**: The hidden colors of transparent pixels do not bleed into the visible edges.
- **Color profiles**: Images with an ICC profile are converted to sRGB when they are loaded. The output is always saved as sRGB. Both filters work directly on the sRGB values, like AMD recommends.
- **NVIDIA and AMD in the same app**: All supported GPUs are in one list and you can change the GPU without a restart.
- **Batch mode**: Processes a whole folder with one or more GPUs.

Implementation details:
- The input image is a 2D texture. This was the fastest option on both NVIDIA and AMD.
- All math is done in 32-bit floats. The image between EASU and RCAS is stored as 16-bit floats (half). With 8 bits per color the sharpening also increases the rounding errors.
- The GPU code is built with fast math. In the tests the result of each filter changed by 1 color level (out of 255) at most.

# GUI

<p align="center">
  <img src="docs/main_window.png" width="900" alt="The main window with a photo of a kitten. The left half shows the original image, the right half shows it after 2x upscaling and sharpening with the maximum sharpness." />
</p>

<p align="center">
  <img src="docs/batch_mode.png" width="640" alt="The batch window while it processes the samples folder with two GPUs. 3 of 5 images are finished." />
</p>

# Batch mode

With more than one GPU, each image goes to the GPU that will probably finish it first. A second GPU does not always help. A fast GPU already waits for the CPU threads, because loading and saving the files takes more time than the filters:
- An RX 7600 together with an integrated GPU was up to 28% faster than the better one alone.
- An RTX 4070 SUPER was faster without the RX 7600.

# File formats

| Format | Loading and saving |
|---|---|
| JPEG | libjpeg-turbo |
| PNG | libpng with zlib-ng |
| BMP, TIFF, WebP | Qt |

JPEG and PNG do not use Qt because it is slower: saving is about 5 times faster now and loading 1.5 to 2 times. Unusual files (for example CMYK JPEG or 16-bit PNG) are still loaded with Qt.

JPEG and WebP have a quality setting from `75` to `100`, the default is `95`. JPEG files always keep the full color resolution (4:4:4). WebP is lossless with `100`. EXIF metadata is not copied to the output.

# Controls

| Control | Description |
|---|---|
| **Open, Save, Batch** | `Ctrl+O`, `Ctrl+S`, `Ctrl+B`. You can also drop an image into the window. |
| **GPU** | The GPU for the preview. It is also the main GPU of the batch. |
| **Upscale** | `1.0x (Native)`, `1.25x`, `1.5x`, `2.0x` |
| **Radius** | `1-4 px` |
| **Denoise** | Sharpens noisy areas less. |
| **Sharpness** | `0.00-1.00`, the same range as FSR 1.0. |
| **JPEG/WebP Quality** | In the `File` menu and in the batch window. It is saved for the next start. |

Preview:
- Drag the orange line to compare the original image with the result.
- Hold `Space` to see only the original image.
- Use the mouse wheel to zoom from `5%` to `1600%` and drag the image to move it. Above `150%` the pixels are shown without smoothing.
- `Ctrl+0` fits the image to the window, `Ctrl+1` shows it in its original size.

# Performance

Measured with radius 1 and denoise. **Kernel** is the GPU time of the filters. **Total** also has the upload of the image and the download of the result.

| Image | RTX 4070 SUPER kernel | RTX 4070 SUPER total | RX 7600 kernel | RX 7600 total |
|---|---:|---:|---:|---:|
| 1920x1080, sharpen | 0.04 ms | 0.76 ms | 0.15 ms | 6.2 ms |
| 3840x2160, sharpen | 0.15 ms | 2.8 ms | 0.39 ms | 21.8 ms |
| 1920x1080 to 3840x2160 | 0.53 ms | 2.2 ms | 1.3 ms | 14.4 ms |
| 3840x2160 to 7680x4320 | 2.0 ms | 8.4 ms | 4.9 ms | 54.5 ms |

Batch speed in images per second, with a Ryzen 7 7800X3D. This includes loading and saving the files:

| Images | RTX 4070 SUPER | RX 7600 |
|---|---:|---:|
| 1920x1080 JPEG, sharpen | 346 | 183 |
| 1920x1080 PNG, sharpen | 128 | 105 |
| 3840x2160 JPEG to 7680x4320 | 39 | 18 |

# Build

Open `hipCAS.sln`, choose `Release` or `Debug` and build the solution. It has three projects:

| Project | Output | Compiler | GPUs |
|---|---|---|---|
| `hipCAS-AMD` | `hipCAS-AMD.dll` | ROCm 7.2 `clang++` with the `v143` libraries | `gfx10-3-generic`, `gfx11-generic`, `gfx12-generic` |
| `hipCAS-CUDA` | `hipCAS-CUDA.dll` | CUDA 13.5 `nvcc` with `v145` | `sm_75`, `sm_86`, `sm_89` |
| `hipCAS-GUI` | `hipCAS-GUI.exe` | MSVC `v145` | |

Both DLLs are compiled from the same source files in `hipCAS-Lib`. The application and the DLLs are copied to `x64\Release\hipCAS-GUI` or `x64\Debug\hipCAS-GUI`. The application also works with only one of the DLLs.

NOTE: Without the CUDA Toolkit the build shows a warning and skips `hipCAS-CUDA.dll`. The HIP SDK is needed for both DLLs.

NOTE: A new `.cpp` file in `hipCAS-Lib` must be added to both `hipCAS-AMD` and `hipCAS-CUDA`.

You need:
1. **Visual Studio 2026** with the `v145` and `v143` build tools. ROCm 7.2 needs `v143`.
2. **AMD HIP SDK (ROCm) 7.2**, with `HIP_PATH` set.
3. **NVIDIA CUDA Toolkit 13.5**, with `CUDA_PATH_V13_5` set. It is needed only for `hipCAS-CUDA.dll`.
4. **Qt 6.12.0 MSVC 2022 64-bit** in `C:\Qt\6.12.0\msvc2022_64` and the Qt VS Tools (`QtMsBuild`).

# Third-party libraries

`hipCAS-GUI/libs` has the headers, import libraries and DLLs of these libraries. The build copies the DLLs next to `hipCAS-GUI.exe`.

- [libjpeg-turbo](https://github.com/libjpeg-turbo/libjpeg-turbo) (`jpeg62.dll`). This software is based in part on the work of the Independent JPEG Group.
- [libpng](https://github.com/pnggroup/libpng) (`libpng16.dll`)
- [zlib-ng](https://github.com/zlib-ng/zlib-ng) (`zlib1.dll`)

Full license texts and notices for all shipped components are in [LICENSES/README.md](LICENSES/README.md) and are copied into `licenses/` next to `hipCAS-GUI.exe`.
