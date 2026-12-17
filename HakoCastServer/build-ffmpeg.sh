#!/bin/bash
# アプリに同梱する ffmpeg / ffprobe を、必要な機能だけの LGPL 構成で作る。
# できたファイルは FFmpeg/ に置く（リポジトリには含めない）。アプリをビルドする前に 1 回実行する。
# meson・ninja・pkg-config が必要（brew install meson ninja pkgconf）
set -euo pipefail

VERSION=9.1
SHA256=1a4d394ae63d190a526cd052eb4415c156b5c5e2df37efab41a7de0b8fde2433
# AV1 の読み込みに使う。FFmpeg 自身の av1 は M3 以降でしか動かず、-hwaccel を付けると dav1d より優先されるため外す
DAV1D_VERSION=1.5.5
DAV1D_SHA256=ca96b1d0ba3f01f55de7231d775892b64994ba061aaeeaaa4f662a390b3abf9e
export MACOSX_DEPLOYMENT_TARGET=13.0

OUT="$(cd "$(dirname "$0")" && pwd)/FFmpeg"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
cd "$WORK"

curl -fsSLO "https://downloads.videolan.org/pub/videolan/dav1d/$DAV1D_VERSION/dav1d-$DAV1D_VERSION.tar.xz"
echo "$DAV1D_SHA256  dav1d-$DAV1D_VERSION.tar.xz" | shasum -a 256 -c -
tar xf "dav1d-$DAV1D_VERSION.tar.xz"
meson setup dav1d-build "dav1d-$DAV1D_VERSION" --prefix="$WORK/dav1d" --libdir=lib --buildtype=release \
    --default-library=static -Denable_tools=false -Denable_tests=false
ninja -C dav1d-build install
export PKG_CONFIG_LIBDIR="$WORK/dav1d/lib/pkgconfig"

curl -fsSLO "https://ffmpeg.org/releases/ffmpeg-$VERSION.tar.xz"
echo "$SHA256  ffmpeg-$VERSION.tar.xz" | shasum -a 256 -c -
tar xf "ffmpeg-$VERSION.tar.xz"
cd "ffmpeg-$VERSION"

# 読み込める形式は減らさず、書き出しに使う機能だけを選ぶ
./configure \
    --arch=arm64 --cc=clang \
    --extra-cflags=-mmacosx-version-min=13.0 --extra-ldflags=-mmacosx-version-min=13.0 --extra-libs=-liconv \
    --disable-autodetect --enable-videotoolbox --enable-zlib --enable-bzlib --enable-iconv --enable-libdav1d \
    --disable-doc --disable-debug --disable-ffplay --disable-network --disable-devices \
    --disable-decoder=av1 \
    --disable-encoders --enable-encoder=h264_videotoolbox,aac,mjpeg,webvtt \
    --disable-muxers --enable-muxer=hls,mp4,webvtt,image2 \
    --disable-protocols --enable-protocol=file \
    --disable-filters --enable-filter=aformat,anull,aresample,atrim,bwdif,crop,format,fps,hflip,hwdownload,hwupload,null,overlay,pad,rotate,scale,scale_vt,setsar,tile,tpad,transpose,trim,vflip
make -j"$(sysctl -n hw.ncpu)" ffmpeg ffprobe

mkdir -p "$OUT"
cp ffmpeg ffprobe "$OUT/"
{
    echo "FFmpeg $VERSION（LGPL 2.1 以降）"
    echo "ソース：https://ffmpeg.org/releases/ffmpeg-$VERSION.tar.xz"
    echo "ビルド方法：https://github.com/motokijinde/hakocast/blob/main/HakoCastServer/build-ffmpeg.sh"
    echo "This software is based in part on the work of the Independent JPEG Group."
    echo
    cat COPYING.LGPLv2.1
} > "$OUT/LICENSE.ffmpeg"
{
    cat "../dav1d-$DAV1D_VERSION/COPYING"
    echo
    cat "../dav1d-$DAV1D_VERSION/doc/PATENTS"
} > "$OUT/LICENSE.dav1d"
"$OUT/ffmpeg" -hide_banner -L | head -5
