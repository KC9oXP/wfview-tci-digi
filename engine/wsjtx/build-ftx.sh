#!/usr/bin/env bash
# Builds the FT8/FT4 decoder library for wfview TCI Digi from the WSJT-X
# Fortran sources in this folder (WSJT-X 3.0.2, GPLv3).
#
#   Linux   -> libftx.so    + libftx_tx.so      (needs gfortran and libfftw3-dev)
#   macOS   -> libftx.dylib + libftx_tx.dylib   (brew install gcc fftw)
#   Windows -> ftx.dll      + ftx_tx.dll        (MSYS2 MINGW64 shell:
#                              pacman -S mingw-w64-x86_64-gcc-fortran mingw-w64-x86_64-fftw)
#              linked statically, so the DLLs need no other DLLs.
#
# The two files are the same code: the app decodes with the first and makes its
# transmit audio with the second, so the two never share WSJT-X's internal state
# (saved arrays, the hashed-call table) from two threads at once.
#
# Usage: build-ftx.sh [output-dir]      (default: ./build)
# The app loads the library at run time (src/FtxLibrary.cpp), so it is built
# with any compiler (MSVC included) without linking to Fortran.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
out="${1:-$here/build}"
mkdir -p "$out/obj"
cd "$out/obj"
FC="${FC:-gfortran}"
CC="${CC:-gcc}"
FFLAGS="-O2 -fPIC -funroll-all-loops -fno-second-underscore -fallow-argument-mismatch -w"
# Paths may have spaces ("E:/Software Projects/..."): keep them in arrays.
inc=(-I"$here" -I"$here/ft8" -I"$here/ft4")
# fftw3.f03 (FFTW's Fortran interface) lives in the compiler's include dir or FFTW's.
for d in /usr/include /usr/local/include /opt/homebrew/include /mingw64/include "${FFTW_INC:-}"; do
  [ -n "$d" ] && [ -f "$d/fftw3.f03" ] && inc+=(-I"$d")
done
os="$(uname -s)"
case "$os" in
  MINGW*|MSYS*) pre=""    ; ext="dll"   ;;
  Darwin)       pre="lib" ; ext="dylib" ;;
  *)            pre="lib" ; ext="so"    ;;
esac

# Modules first, in dependency order, then everything else.
mods="timer_module shmem_stub crc packjt 77bit_packjt77 fftw3mod ft8/ft8_a7 ft8_decode ft4_decode ftx_capi"
objs=()
compile() { # $1 = source path relative to $here
  local src="$here/$1" o
  o="$(echo "${1%.f90}" | tr '/' '_').o"
  "$FC" $FFLAGS "${inc[@]}" -c "$src" -o "$o"
  objs+=("$o")
}
for m in $mods; do
  case "$m" in
    77bit_packjt77) compile packjt77.f90 ;;
    *) compile "$m.f90" ;;
  esac
done
for f in $(cd "$here" && ls *.f90 ft8/*.f90 ft4/*.f90); do
  case "$f" in
    timer_module.f90|shmem_stub.f90|crc.f90|packjt.f90|packjt77.f90|fftw3mod.f90|ft8/ft8_a7.f90|ft8_decode.f90|ft4_decode.f90|ftx_capi.f90) continue ;;
    *_params.f90|ft8/ldpc_*.f90|pfx.f90) continue ;;   # included by other files
  esac
  compile "$f"
done
"$CC" -O2 -fPIC -c "$here/crc14.c" -o crc14.o
objs+=(crc14.o)

link() { # $1 = library name without prefix / extension
  local target="$out/$pre$1.$ext"
  case "$os" in
    MINGW*|MSYS*)
      "$FC" -shared -o "$target" "${objs[@]}" -static -lfftw3f -lm -Wl,--export-all-symbols ;;
    Darwin)
      "$FC" -dynamiclib -o "$target" "${objs[@]}" -L/opt/homebrew/lib -L/usr/local/lib -lfftw3f \
        -install_name "@rpath/$pre$1.$ext" ;;
    *)
      "$FC" -shared -o "$target" "${objs[@]}" -lfftw3f -lm -Wl,-z,defs ;;
  esac
  echo "Built $target"
}
link ftx
link ftx_tx
