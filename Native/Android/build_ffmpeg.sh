#!/usr/bin/env bash
set -euo pipefail

root=$(cygpath -u "$ROOD_MEDIA_ROOT")
ndk=$(cygpath -u "$ROOD_MEDIA_NDK")
export PATH="$root/deps/gnu-make/usr/bin:$root/deps/pkgconf/mingw64/bin:$ndk:/usr/bin:$PATH"
export PKG_CONFIG_LIBDIR="$(cygpath -m "$root/ffmpeg/pkgconfig")"
unset PKG_CONFIG_PATH
source=$(cygpath -m "$root/deps/ffmpeg-8.1.3")

cd "$root/ffmpeg"
mkdir -p pkgconfig
cat > pkgconfig/aom.pc <<'EOF'
Name: aom
Description: Android AV1 encoder
Version: 3.13.1
Libs: -L../aom-arm64 -laom -lm
Cflags: -I../deps/libaom-3.13.1
EOF

# The APK runs only this separate converter executable. Restrict the build
# to local PSX STR input, AV1/FLAC encoding, and the two output formats.
# Keep the host checkout path out of diagnostics and the recorded configuration.
CFLAGS="${CFLAGS:+$CFLAGS }-fmacro-prefix-map=$source=ffmpeg" ../deps/ffmpeg-8.1.3/configure \
  --target-os=android --arch=aarch64 --enable-cross-compile \
  --cc='clang --target=aarch64-linux-android26' \
  --ld='clang --target=aarch64-linux-android26' \
  --host-cc='clang --target=x86_64-pc-windows-msvc' --host-extralibs='' \
  --ar=llvm-ar --nm=llvm-nm --ranlib=llvm-ranlib --strip=llvm-strip \
  --pkg-config=pkgconf.exe --pkg-config-flags=--static \
  --extra-ldflags='-Wl,-z,max-page-size=16384' \
  --disable-autodetect --disable-network --disable-everything \
  --disable-doc --disable-debug --disable-asm --disable-avdevice \
  --disable-ffplay --disable-ffprobe --disable-gpl --disable-nonfree \
  --enable-small --enable-ffmpeg --enable-libaom \
  --enable-demuxer=str --enable-decoder=mdec,adpcm_xa \
  --enable-encoder=libaom_av1,flac --enable-muxer=matroska,flac \
  --enable-protocol=file,pipe --enable-filter=aresample,format,aformat,scale
# A media build runs when the configuration changes. Recompile objects even
# when their source files did not change.
make -B -j12 ffmpeg
cp ffmpeg ffmpeg-android
