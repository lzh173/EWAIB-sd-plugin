#!/usr/bin/env bash
# FFTW 3.3.10: Android arm64-v8a / API 26 / NDK r27, single precision,
# static PIC + NEON. Run with bash; requires curl, sha256sum, tar and make.
#
# CI (after installing ndk;27.0.12077973):
#   bash scripts/build-android-fftw.sh \
#     --ndk "$ANDROID_HOME/ndk/27.0.12077973" --jobs 2
# Add to the existing Android plugin CMake invocation:
#   -DEWAIB_USE_FFTW=ON \
#   -DFFTW3F_INCLUDE_DIR="$PWD/build/android-fftw/install/include" \
#   -DFFTW3F_LIBRARY="$PWD/build/android-fftw/install/lib/libfftw3f.a"
# Keep ANDROID_ABI=arm64-v8a, ANDROID_PLATFORM=android-26,
# ANDROID_STL=c++_static and ANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON.
# FFTW itself is C: it has no STL runtime dependency.
#
# Use the release's generated configure, not autoreconf or its CMake build:
# CMakeLists.txt in 3.3.10 has no NEON option/codelet wiring. configure.ac
# lines 191-204 and 399-408 support --enable-neon on aarch64 without the
# ARMv7-only -mfpu=neon. Makefile.am lines 92-95 wire both NEON codelet sets.
# Pinning the release digest, NDK, target and flags makes CI repeatable;
# this does not promise bit-identical archives across different host OSes.
set -euo pipefail

readonly version=3.3.10
readonly sha256=56c932549852cddcfafdab3820b0200c7742675be92179e59e6215b340e26467
readonly ndk_revision=27.0.12077973
readonly target=aarch64-linux-android26
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
ndk=${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-}}
work="$root/build/android-fftw"
prefix=
jobs=${JOBS:-2}
fail() { printf 'error: %s\n' "$*" >&2; exit 1; }
usage() {
    printf '%s\n' 'Usage: bash scripts/build-android-fftw.sh [--ndk DIR] [--work-dir DIR] [--prefix DIR] [--jobs N]'
    printf '%s\n' 'Defaults: ANDROID_NDK_HOME/ANDROID_NDK_ROOT, build/android-fftw, WORK/install, 2 jobs.'
}
while (($#)); do
    case "$1" in
        --ndk|--work-dir|--prefix|--jobs)
            (($# >= 2)) || fail "Missing value for $1"
            case "$1" in
                --ndk) ndk=$2 ;;
                --work-dir) work=$2 ;;
                --prefix) prefix=$2 ;;
                --jobs) jobs=$2 ;;
            esac
            shift 2 ;;
        -h|--help) usage; exit 0 ;;
        *) fail "Unknown argument: $1" ;;
    esac
done
[[ $jobs =~ ^[1-9][0-9]*$ ]] || fail '--jobs must be a positive integer'
[[ -n $ndk ]] || fail 'Pass --ndk pointing to NDK 27.0.12077973'
for tool in curl sha256sum tar make awk grep; do
    command -v "$tool" >/dev/null || fail "Required tool missing: $tool"
done
# Accept Windows drive paths when running in MSYS/Git Bash.
if command -v cygpath >/dev/null; then
    ndk=$(cygpath -u "$ndk")
    work=$(cygpath -u "$work")
    [[ -z $prefix ]] || prefix=$(cygpath -u "$prefix")
fi
ndk=$(cd -- "$ndk" && pwd)
[[ -f $ndk/source.properties ]] || fail "Not an NDK directory: $ndk"
actual_revision=$(awk '/^Pkg.Revision/ { gsub(/\r/, ""); print $3 }' "$ndk/source.properties")
[[ $actual_revision == "$ndk_revision" ]] || fail "Expected NDK $ndk_revision, got $actual_revision"
case "$(uname -s)" in
    Linux) host=linux-x86_64 ;;
    Darwin) host=darwin-x86_64 ;;
    MINGW*|MSYS*|CYGWIN*) host=windows-x86_64 ;;
    *) fail "Unsupported build host: $(uname -s)" ;;
esac
toolchain="$ndk/toolchains/llvm/prebuilt/$host"
[[ -x $toolchain/bin/clang || -x $toolchain/bin/clang.exe ]] || fail "Missing NDK clang: $toolchain"
mkdir -p -- "$work"
work=$(cd -- "$work" && pwd)
prefix=${prefix:-$work/install}
mkdir -p -- "$prefix"
prefix=$(cd -- "$prefix" && pwd)
# Autotools/libtool do not reliably support whitespace in these paths.
[[ "$ndk$work$prefix" != *[[:space:]]* ]] || fail 'NDK, work and install paths must not contain whitespace'
# Keep all temporary compiler and download files on the selected work drive.
mkdir -p -- "$work/tmp"
export TMPDIR="$work/tmp" TMP="$work/tmp" TEMP="$work/tmp"
# configure's compiler commands include the target explicitly; do not use the
# Windows NDK .cmd driver wrappers from a POSIX shell.
export CC="$toolchain/bin/clang --target=$target"
export AR="$toolchain/bin/llvm-ar" RANLIB="$toolchain/bin/llvm-ranlib"
export NM="$toolchain/bin/llvm-nm" STRIP="$toolchain/bin/llvm-strip"
# FFTW 3.3.10's neon.c uses bare unix/linux macros for an ARMv7 SIGILL
# opcode probe. NDK AArch64 defines those aliases too, but that opcode is
# not valid on arm64; undefine only the aliases so its arm64-safe fallback
# (NEON is mandatory in AArch64) is compiled. __linux__/__unix__ stay intact.
export CFLAGS='-O3 -fPIC -march=armv8-a -ffp-contract=fast -Uunix -Ulinux'
export CPPFLAGS='' LDFLAGS='' LIBS=''
# Deterministic archive member metadata; avoid host-specific tuning/fast-math.
export ZERO_AR_DATE=1 SOURCE_DATE_EPOCH=1632096000 LC_ALL=C
archive="$work/fftw-$version.tar.gz"
if [[ ! -f $archive ]]; then
    curl --fail --location --retry 3 --output "$archive.part" "https://www.fftw.org/fftw-$version.tar.gz"
    mv -- "$archive.part" "$archive"
fi
printf '%s  %s\n' "$sha256" "$archive" | sha256sum --check -
src="$work/fftw-$version"
if [[ ! -f $src/configure ]]; then
    tar -xzf "$archive" -C "$work"
fi
build="$work/build-arm64-api26"
mkdir -p -- "$build"
cd -- "$build"
# Do not inherit host configure cache/site settings or compile other precisions.
export CONFIG_SITE=/dev/null
bash "$src/configure" --build="$(bash "$src/config.guess")" \
    --host=aarch64-linux-android --prefix="$prefix" --libdir="$prefix/lib" \
    --enable-single --enable-neon --enable-static --disable-shared --with-pic \
    --disable-threads --disable-openmp --disable-mpi --disable-fortran --disable-doc
# FFTW 3.3.10's release tarball carries generated configure files but not the
# generated libtool wrapper; config.status creates it without autoreconf.
"$build/config.status" libtool
# Verify the actual generated configuration, not just accepted CLI arguments.
grep -q '^#define FFTW_SINGLE 1$' config.h
grep -q '^#define HAVE_NEON 1$' config.h
# Build the configured tree so autotools generates and builds every library
# dependency (including kernel/libkernel.la) on a clean runner. We deliberately
# do not run `make install`, which would install cross-built test/tools.
make -j"$jobs"
# Install only the two artifacts consumed by this project. Avoid `make install`,
# whose recursive autotools target also tries to install cross-built test/tools.
lib="$prefix/lib/libfftw3f.a"
mkdir -p -- "$prefix/include" "$prefix/lib"
install -m 644 .libs/libfftw3f.a "$lib"
install -m 644 "$src/api/fftw3.h" "$prefix/include/fftw3.h"
[[ -s $lib && -s $prefix/include/fftw3.h ]] || fail 'Missing installed archive/header'
# llvm-readelf expects an ELF object, not an archive. Extract every member and
# inspect its header so a host or ARMv7 object cannot pass this check.
inspect="$build/archive-members"
rm -rf -- "$inspect"
mkdir -p -- "$inspect"
(
    cd -- "$inspect"
    "$toolchain/bin/llvm-ar" x "$lib"
)
shopt -s nullglob
members=("$inspect"/*.o)
((${#members[@]} > 0)) || fail 'Static archive contains no object members'
for member in "${members[@]}"; do
    "$toolchain/bin/llvm-readelf" --file-header "$member" |
        awk '/Class:/ { class=$2 } /Machine:/ { machine=$2 }
             END { exit !(class == "ELF64" && machine == "AArch64") }'
done
"$NM" --defined-only "$lib" > archive-symbols.txt
grep -q 'fftwf_plan_dft_1d$' archive-symbols.txt
# Verify both NEON codelet libraries were selected by the generated Makefile;
# their objects are folded into the installed monolithic libfftw3f.a.
grep -q 'dft/simd/neon/libdft_neon_codelets.la' Makefile
grep -q 'rdft/simd/neon/librdft_neon_codelets.la' Makefile
# Link a small shared consumer with strict resolution to check PIC and catch
# accidentally introduced FFTW/OpenMP/C++ shared runtime dependencies.
printf '%s\n' '#include <fftw3.h>' \
    'void fftw_link_check(fftwf_complex *p) {' \
    '  fftwf_plan q = fftwf_plan_dft_1d(64, p, p, FFTW_FORWARD, FFTW_ESTIMATE);' \
    '  if (q) { fftwf_execute(q); fftwf_destroy_plan(q); }' \
    '}' > link-check.c
"$toolchain/bin/clang" --target="$target" -fPIC -shared \
    -I"$prefix/include" link-check.c "$lib" -lm \
    -Wl,-z,defs -Wl,-z,max-page-size=16384 -o link-check.so
"$toolchain/bin/llvm-readelf" --dynamic link-check.so > link-check-dynamic.txt
awk '/\(NEEDED\)/ { if ($0 !~ /\[(libc|libm|libdl)\.so\]/) bad=1 }
     END { exit bad }' link-check-dynamic.txt
printf '\nVerified: FFTW %s, %s, static PIC, single precision, NEON\n' "$version" "$target"
printf 'FFTW3F_INCLUDE_DIR=%s/include\nFFTW3F_LIBRARY=%s/lib/libfftw3f.a\n' "$prefix" "$prefix"
printf 'Inspection logs and shared-link probe: %s\n' "$build"
