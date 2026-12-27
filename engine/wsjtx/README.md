# WSJT-X FT8 / FT4 decoder and encoder (for wfview TCI Digi)

These are WSJT-X's own Fortran sources for FT8 and FT4, taken unchanged from
WSJT-X 3.0.2 (https://github.com/WSJTX/wsjtx, commit 967c85a6, September 2026):
only the files that the FT8 and FT4 decoders and encoders need. WSJT-X is by
Joe Taylor K1JT, Steve Franke K9AN, Bill Somerville G4WJS and the WSJT
Development Team, and is licensed under the GNU GPL version 3 (COPYING here,
the same licence as wfview TCI Digi). The copyright notice WSJT-X asks for is in
`NOTICE.txt`; the program shows it in Help > About, so keep it when changing either.

Added for wfview TCI Digi (GPLv3):

| File | What it is |
|---|---|
| `ftx_capi.f90` | A plain C interface: `ftx_ft8_decode`, `ftx_ft4_decode`, `ftx_encode`, `ftx_wave`, `ftx_set_calls` |
| `shmem_stub.f90` | Stands in for WSJT-X's Qt shared-memory module (audio is passed directly) |
| `crc14.c` | FT8/FT4 CRC-14, the same result as WSJT-X's Boost-based `crc14.cpp`, without Boost |
| `stdcall.f90` | The `stdcall` subroutine from `lib/qra/q65/q65_set_list.f90` |
| `gfsk_pulse.f90` | From `lib/ft2/` |
| `build-ftx.sh` | Builds the library |

## Building

The app loads the library at run time (`src/FtxLibrary.cpp`), so the app itself
is built as usual (MSVC on Windows) and the library separately with gfortran:

- **Windows**: MSYS2, in a *MSYS2 UCRT64* shell (MSYS2 no longer builds FFTW for MINGW64):
  `pacman -S --needed mingw-w64-ucrt-x86_64-gcc-fortran mingw-w64-ucrt-x86_64-fftw`, then
  `./build-ftx.sh` gives `build/ftx.dll` and `build/ftx_tx.dll`, statically linked when
  MSYS2 has the static libraries (otherwise the DLLs they need are copied beside them).
  Put them all next to `wfview-tci-digi.exe`.
- **Linux**: `sudo apt install gfortran libfftw3-dev`, `./build-ftx.sh` gives
  `build/libftx.so`. Put it next to the program (or in `../lib`, as the AppImage does).
- **macOS**: `brew install gcc fftw`, `./build-ftx.sh` gives `build/libftx.dylib`.
  Put it next to the program or in the bundle's `Contents/Frameworks`.

Without the library the FT8/FT4 tab says so and everything else works.

## How the decoders are called

As WSJT-X's `jt9` does for a recorded file: FT8 at 41, 47 and 50 half-symbols
of 3456 samples (11.8, 13.5 and 14.4 s into the 15 s period, the later passes
subtracting what the earlier ones found), FT4 once with 72576 samples (6.05 s).
Audio is 12000 samples per second, 16-bit, starting at the period start.
