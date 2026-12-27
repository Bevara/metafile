# metafile
This filter reads the drawings of Windows, WMF and EMF, and passes them on to lunasvg as SVG.

| Read | Not read |
|---|---|
| WMF with and without the placeable header, EMF: lines, curves, paths, clips, regions, hatches and patterns, gradients, texts, bitmaps with masks and transparency | drawings made of EMF+ records only (most programs write both kinds, and the EMF ones are drawn); `.wmz` and `.emz`; most of the raster operations |

Texts are drawn with the fonts of lunasvg, each character at the place that the file gives it.
Those fonts have no Chinese, Japanese or Korean characters. The signs of the Symbol font, that
equations are written with, and the usual ones of Wingdings are drawn by this filter.

## Requirements

[CMake](https://cmake.org/) is used as a build system. To install it, follow
[Debian build instructions](developing_in_debian.md).

[Emscripten SDK](https://emscripten.org/) is required for building
WebAssembly artifacts. To install it, follow the
[Download and Install](https://emscripten.org/docs/getting_started/downloads.html)
guide:

```bash
cd $OPT

# Get the emsdk repo.
git clone https://github.com/emscripten-core/emsdk.git

# Enter that directory.
cd emsdk

# Download and install the latest SDK tools.
./emsdk install latest

# Make the "latest" SDK "active" for the current user. (writes ~/.emscripten file)
./emsdk activate latest
```

## Building the accessor

```bash
# Setup EMSDK and other environment variables. In practice EMSDK is set to be
# $OPT/emsdk.
source $OPT/emsdk/emsdk_env.sh

# Assuming you are in the root level of the cloned repo :
emcmake cmake .
emmake make
```

Once built, you can use and distribute metafile_1.wasm with your universal tags.

## Documentation

For more details, please visit our documentation at https://bevara.com/documentation/develop/.
