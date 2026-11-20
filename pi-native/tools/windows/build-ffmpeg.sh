#!/bin/bash
# Builds a minimal, static, decode-only LGPL FFmpeg for the Windows video-folder source.
# Run from the MSYS2 UCRT64 shell. Needs:
#   pacman -S mingw-w64-ucrt-x86_64-{gcc,nasm,dav1d,pkgconf,zlib} make diffutils git
# Usage: tools/windows/build-ffmpeg.sh [prefix]     (default prefix: /h/imagetunnel-deps/ffmpeg)
# Then configure the viewer with -DIT_FFMPEG_DIR=<prefix>.
set -euo pipefail

PREFIX="${1:-/h/imagetunnel-deps/ffmpeg}"
VERSION="n7.1.1"
SRC="$(dirname "$PREFIX")/src/FFmpeg-$VERSION"

if [ ! -d "$SRC" ]; then
  mkdir -p "$(dirname "$SRC")"
  git clone --depth 1 --branch "$VERSION" https://github.com/FFmpeg/FFmpeg.git "$SRC"
fi
cd "$SRC"

# Containers and codecs commonly found in a home video library. FLV1 (Sorenson) is "flv",
# Flash VP6 is "vp6f". AV1 goes through dav1d (BSD), which has no GPL parts.
DEMUXERS="mov,matroska,avi,asf,flv,mpegts,mpegps,m4v,ogg,h264,hevc,mpegvideo"
DECODERS="h264,hevc,vp8,vp9,mpeg1video,mpeg2video,mpeg4,h263,flv,vp6f,msmpeg4v1,msmpeg4v2,msmpeg4v3,wmv1,wmv2,wmv3,vc1,prores,mjpeg,theora,libdav1d"
PARSERS="h264,hevc,vp8,vp9,mpegvideo,mpeg4video,h263,vc1,av1,mjpeg,vp3"

./configure \
  --prefix="$PREFIX" \
  --pkg-config-flags=--static \
  --enable-static --disable-shared \
  --disable-programs --disable-doc --disable-network --disable-debug \
  --disable-autodetect --enable-zlib --enable-libdav1d \
  --disable-everything \
  --enable-protocol=file \
  --enable-demuxer="$DEMUXERS" \
  --enable-decoder="$DECODERS" \
  --enable-parser="$PARSERS" \
  --enable-swscale --disable-avdevice --disable-avfilter --disable-swresample \
  --enable-w32threads --disable-pthreads

make -j"$(nproc)"
make install
echo "FFmpeg installed to $PREFIX (LGPL v2.1+, static, decode-only)."
