#!/bin/bash
# Windows 配布版に同梱する ffmpeg.exe / ffprobe.exe を、必要な機能だけの LGPL 構成で作る。
# 使い方:
#   x64   : MSYS2 UCRT64 シェルで  bash build-ffmpeg.sh x64 [出力先]
#   arm64 : MSYS2 CLANGARM64 シェルで  bash build-ffmpeg.sh arm64 [出力先]
set -euo pipefail

ARCH="${1:-x64}"
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
OUT="${2:-$SCRIPT_DIR/FFmpeg/$ARCH}"

VERSION=9.1
SHA256=1a4d394ae63d190a526cd052eb4415c156b5c5e2df37efab41a7de0b8fde2433
DAV1D_VERSION=1.5.5
DAV1D_SHA256=ca96b1d0ba3f01f55de7231d775892b64994ba061aaeeaaa4f662a390b3abf9e

case "$ARCH" in
    x64)
        FF_ARCH=x86_64
        CC_ARGS=()
        PREFIX=/ucrt64
        ;;
    arm64)
        FF_ARCH=aarch64
        CC_ARGS=(--cc=clang --cxx=clang++ --as=clang)
        PREFIX=/clangarm64
        ;;
    *)
        echo "未対応のアーキテクチャ: $ARCH（x64 または arm64 を指定してください）" >&2
        exit 2
        ;;
esac

# 静的に組み込むライブラリのライセンス文書。足りないときは、時間のかかるビルドの前に止める
ZIMG_LICENSE="$PREFIX/share/doc/zimg/COPYING"
ICONV_LICENSE="$PREFIX/share/licenses/libiconv/COPYING.LIB"
ZLIB_LICENSE="$PREFIX/share/licenses/zlib/LICENSE"
BZIP2_LICENSE="$PREFIX/share/licenses/bzip2/LICENSE"
for f in "$ZIMG_LICENSE" "$ICONV_LICENSE" "$ZLIB_LICENSE" "$BZIP2_LICENSE"; do
    [ -f "$f" ] || { echo "ライセンス文書がありません: $f" >&2; exit 1; }
done

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
cd "$WORK"

MESON_ARGS=()
if [ "$ARCH" = "x64" ]; then
    # ARM64 版 Windows 上で x64 ビルドを行う場合、Meson がホストを aarch64 と誤判定するのを防ぐ
    cat > "$WORK/x86_64.cross" <<'EOF'
[binaries]
c = 'gcc'
ar = 'ar'
strip = 'strip'
pkg-config = 'pkg-config'

[host_machine]
system = 'windows'
cpu_family = 'x86_64'
cpu = 'x86_64'
endian = 'little'
EOF
    MESON_ARGS=(--cross-file "$WORK/x86_64.cross")
fi

curl -fsSLO "https://downloads.videolan.org/pub/videolan/dav1d/$DAV1D_VERSION/dav1d-$DAV1D_VERSION.tar.xz"
echo "$DAV1D_SHA256  dav1d-$DAV1D_VERSION.tar.xz" | sha256sum -c -
tar xf "dav1d-$DAV1D_VERSION.tar.xz"
meson setup dav1d-build "dav1d-$DAV1D_VERSION" "${MESON_ARGS[@]}" --prefix="$WORK/dav1d" --libdir=lib --buildtype=release \
    --default-library=static -Denable_tools=false -Denable_tests=false
ninja -C dav1d-build install
export PKG_CONFIG_PATH="$WORK/dav1d/lib/pkgconfig:${PKG_CONFIG_PATH:-}"

curl -fsSLO "https://ffmpeg.org/releases/ffmpeg-$VERSION.tar.xz"
echo "$SHA256  ffmpeg-$VERSION.tar.xz" | sha256sum -c -
tar xf "ffmpeg-$VERSION.tar.xz"
cd "ffmpeg-$VERSION"

# 読み込める形式は減らさず、書き出しに使う機能だけを選ぶ（外部 MinGW DLL なしで動く静的リンク構成）
./configure \
    --arch="$FF_ARCH" --target-os=mingw32 "${CC_ARGS[@]}" \
    --pkg-config-flags="--static" \
    --extra-ldflags="-static" \
    --extra-libs="-liconv" \
    --disable-autodetect --enable-d3d11va --enable-mediafoundation \
    --enable-w32threads --disable-pthreads \
    --enable-zlib --enable-bzlib --enable-iconv --enable-libdav1d --enable-libzimg \
    --disable-doc --disable-debug --disable-ffplay --disable-network --disable-devices \
    --disable-decoder=av1 \
    --disable-encoders --enable-encoder=h264_mf,aac,mjpeg,webvtt \
    --disable-muxers --enable-muxer=hls,mp4,webvtt,image2 \
    --disable-protocols --enable-protocol=file \
    --disable-filters --enable-filter=aformat,anull,aresample,atrim,bwdif,crop,format,fps,hflip,null,overlay,pad,rotate,scale,setsar,tile,tpad,tonemap,transpose,trim,vflip,zscale
make -j"$(nproc)" ffmpeg.exe ffprobe.exe

mkdir -p "$OUT"
cp ffmpeg.exe ffprobe.exe "$OUT/"
{
    echo "FFmpeg $VERSION（LGPL 2.1 以降）"
    echo "ソース：https://ffmpeg.org/releases/ffmpeg-$VERSION.tar.xz"
    echo "ビルド方法：https://github.com/motokijinde/hakocast/blob/main/HakoCastServerWin/build-ffmpeg.sh"
    echo "This software is based in part on the work of the Independent JPEG Group."
    echo
    cat COPYING.LGPLv2.1
} > "$OUT/LICENSE.ffmpeg"
{
    cat "../dav1d-$DAV1D_VERSION/COPYING"
    echo
    cat "../dav1d-$DAV1D_VERSION/doc/PATENTS"
} > "$OUT/LICENSE.dav1d"
{
    echo "libiconv（LGPL 2.1 以降）"
    echo "ソース：https://packages.msys2.org/base/mingw-w64-libiconv"
    echo
    cat "$ICONV_LICENSE"
} > "$OUT/LICENSE.libiconv"
cp "$ZIMG_LICENSE" "$OUT/LICENSE.zimg"
cp "$ZLIB_LICENSE" "$OUT/LICENSE.zlib"
cp "$BZIP2_LICENSE" "$OUT/LICENSE.bzip2"
"$OUT/ffmpeg.exe" -hide_banner -L | awk 'NR<=5'
