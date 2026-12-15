#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
FFMPEG_VERSION="7.1.6"
WORK_DIR="/tmp/loopy_ffmpeg_build"
TARBALL="$WORK_DIR/ffmpeg-${FFMPEG_VERSION}.tar.xz"
SRC_DIR="$WORK_DIR/ffmpeg-${FFMPEG_VERSION}"
OUT_XCFRAMEWORK="$SCRIPT_DIR/LoopyFFmpeg.xcframework"
MIN_IOS="18.0"
CPU_COUNT="$(sysctl -n hw.ncpu)"

mkdir -p "$WORK_DIR"
if [ ! -f "$TARBALL" ]; then
    echo "==> Downloading FFmpeg ${FFMPEG_VERSION}..."
    curl -L -o "$TARBALL" "https://ffmpeg.org/releases/ffmpeg-${FFMPEG_VERSION}.tar.xz"
fi

if [ ! -d "$SRC_DIR" ]; then
    echo "==> Extracting FFmpeg ${FFMPEG_VERSION}..."
    tar -xf "$TARBALL" -C "$WORK_DIR"
fi

cp -f "$SRC_DIR/COPYING.LGPLv2.1" "$SCRIPT_DIR/LICENSE.LGPLv2.1"

build_slice() {
    local PLATFORM="$1"   # iphoneos | iphonesimulator
    local ARCH="$2"       # arm64
    local BUILD_DIR="$WORK_DIR/build_${PLATFORM}_${ARCH}"
    local PREFIX="$WORK_DIR/install_${PLATFORM}_${ARCH}"
    local FW_DIR="$WORK_DIR/fw_${PLATFORM}_${ARCH}/LoopyFFmpeg.framework"

    local SDK_PATH
    SDK_PATH="$(xcrun --sdk "$PLATFORM" --show-sdk-path)"
    local CC
    CC="$(xcrun --sdk "$PLATFORM" --find clang)"

    local MIN_FLAG
    if [ "$PLATFORM" = "iphoneos" ]; then
        MIN_FLAG="-mios-version-min=${MIN_IOS}"
    else
        MIN_FLAG="-mios-simulator-version-min=${MIN_IOS}"
    fi

    local COMMON_FLAGS="-arch ${ARCH} -isysroot ${SDK_PATH} ${MIN_FLAG} -O2 -fembed-bitcode-marker=0"
    COMMON_FLAGS="-arch ${ARCH} -isysroot ${SDK_PATH} ${MIN_FLAG} -O2"

    local EXTRA_CONF=""
    if [ "$ARCH" = "x86_64" ]; then
        EXTRA_CONF="--disable-asm"
    fi

    if [ ! -f "$PREFIX/lib/libavformat.a" ]; then
        echo "==> Configuring FFmpeg (${PLATFORM} ${ARCH})..."
        rm -rf "$BUILD_DIR" "$PREFIX"
        mkdir -p "$BUILD_DIR" "$PREFIX"

        pushd "$BUILD_DIR" >/dev/null
        "$SRC_DIR/configure" \
            --prefix="$PREFIX" \
            --enable-cross-compile \
            --target-os=darwin \
            --arch="$ARCH" \
            $EXTRA_CONF \
            --cc="$CC" \
            --extra-cflags="$COMMON_FLAGS" \
            --extra-ldflags="$COMMON_FLAGS" \
            --enable-static \
            --disable-shared \
            --disable-gpl \
            --disable-nonfree \
            --disable-programs \
            --disable-doc \
            --disable-debug \
            --disable-network \
            --disable-devices \
            --disable-avdevice \
            --disable-avfilter \
            --disable-postproc \
            --disable-everything \
            --enable-videotoolbox \
            --enable-audiotoolbox \
            --enable-zlib \
            --enable-bzlib \
            --enable-iconv \
            --enable-protocol=file \
            --enable-demuxer=matroska,avi,flv,asf,ogg,mpegts,mpegps,mov \
            --enable-muxer=mp4,srt,webvtt \
            --enable-decoder=h264,hevc,mpeg4,msmpeg4v1,msmpeg4v2,msmpeg4v3,wmv1,wmv2,wmv3,vc1,vp8,vp9,av1,flv,mpeg2video,mjpeg,aac,mp3,mp3float,mp2,mp2float,ac3,eac3,dca,opus,vorbis,flac,wmav1,wmav2,adpcm_ima_wav,adpcm_ms,pcm_u8,pcm_alaw,pcm_mulaw,pcm_s16le,pcm_s16be,pcm_s24le,pcm_s32le,pcm_f32le,alac,subrip,srt,ass,ssa,webvtt,mov_text,text \
            --enable-encoder=h264_videotoolbox,hevc_videotoolbox,aac_at,aac,srt,subrip \
            --enable-parser=h264,hevc,mpeg4video,vp8,vp9,aac,ac3,dca,mpegaudio,opus,vorbis,flac \
            --enable-bsf=h264_mp4toannexb,hevc_mp4toannexb,aac_adtstoasc,extract_extradata,dump_extra

        echo "==> Compiling FFmpeg (${PLATFORM} ${ARCH}) with ${CPU_COUNT} jobs..."
        make -j"$CPU_COUNT"
        make install
        popd >/dev/null
    else
        echo "==> Reusing cached FFmpeg static libs for ${PLATFORM} ${ARCH}"
    fi

    echo "==> Building dynamic LoopyFFmpeg.framework (${PLATFORM} ${ARCH})..."
    rm -rf "$FW_DIR"
    mkdir -p "$FW_DIR/Headers" "$FW_DIR/Modules"

    "$CC" $COMMON_FLAGS -g \
        -I"$PREFIX/include" \
        -I"$SCRIPT_DIR" \
        -c "$SCRIPT_DIR/loopy_ffmpeg_converter.c" \
        -o "$WORK_DIR/loopy_ffmpeg_converter_${PLATFORM}_${ARCH}.o"

    "$CC" $COMMON_FLAGS -g \
        -dynamiclib \
        -install_name "@rpath/LoopyFFmpeg.framework/LoopyFFmpeg" \
        -Wl,-dead_strip \
        "$WORK_DIR/loopy_ffmpeg_converter_${PLATFORM}_${ARCH}.o" \
        "$PREFIX/lib/libavformat.a" \
        "$PREFIX/lib/libavcodec.a" \
        "$PREFIX/lib/libswresample.a" \
        "$PREFIX/lib/libswscale.a" \
        "$PREFIX/lib/libavutil.a" \
        -framework VideoToolbox \
        -framework AudioToolbox \
        -framework CoreMedia \
        -framework CoreVideo \
        -framework CoreFoundation \
        -framework Security \
        -lz -lbz2 -liconv \
        -o "$FW_DIR/LoopyFFmpeg"

    cp "$SCRIPT_DIR/LoopyFFmpeg.h" "$FW_DIR/Headers/LoopyFFmpeg.h"

    cat > "$FW_DIR/Modules/module.modulemap" <<'EOF'
framework module LoopyFFmpeg {
    umbrella header "LoopyFFmpeg.h"
    export *
    module * { export * }
}
EOF

    local PLATFORM_NAME
    if [ "$PLATFORM" = "iphoneos" ]; then
        PLATFORM_NAME="iPhoneOS"
    else
        PLATFORM_NAME="iPhoneSimulator"
    fi

    cat > "$FW_DIR/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleDevelopmentRegion</key>
    <string>en</string>
    <key>CFBundleExecutable</key>
    <string>LoopyFFmpeg</string>
    <key>CFBundleIdentifier</key>
    <string>com.lbh.loopy.LoopyFFmpeg</string>
    <key>CFBundleInfoDictionaryVersion</key>
    <string>6.0</string>
    <key>CFBundleName</key>
    <string>LoopyFFmpeg</string>
    <key>CFBundlePackageType</key>
    <string>FMWK</string>
    <key>CFBundleShortVersionString</key>
    <string>${FFMPEG_VERSION}</string>
    <key>CFBundleVersion</key>
    <string>1</string>
    <key>MinimumOSVersion</key>
    <string>${MIN_IOS}</string>
    <key>CFBundleSupportedPlatforms</key>
    <array>
        <string>${PLATFORM_NAME}</string>
    </array>
</dict>
</plist>
EOF

    ls -lh "$FW_DIR/LoopyFFmpeg"
    rm -rf "${FW_DIR}.dSYM"
    dsymutil "$FW_DIR/LoopyFFmpeg" -o "${FW_DIR}.dSYM"
}

build_slice iphoneos arm64
build_slice iphonesimulator arm64
build_slice iphonesimulator x86_64

echo "==> Creating fat iphonesimulator framework (arm64 + x86_64)..."
SIM_FAT_FW="$WORK_DIR/fw_iphonesimulator_fat/LoopyFFmpeg.framework"
rm -rf "$SIM_FAT_FW" "${SIM_FAT_FW}.dSYM"
mkdir -p "$(dirname "$SIM_FAT_FW")"
cp -R "$WORK_DIR/fw_iphonesimulator_arm64/LoopyFFmpeg.framework" "$SIM_FAT_FW"
lipo -create \
    "$WORK_DIR/fw_iphonesimulator_arm64/LoopyFFmpeg.framework/LoopyFFmpeg" \
    "$WORK_DIR/fw_iphonesimulator_x86_64/LoopyFFmpeg.framework/LoopyFFmpeg" \
    -output "$SIM_FAT_FW/LoopyFFmpeg"
dsymutil "$SIM_FAT_FW/LoopyFFmpeg" -o "${SIM_FAT_FW}.dSYM"

echo "==> Packaging LoopyFFmpeg.xcframework..."
rm -rf "$OUT_XCFRAMEWORK"
xcodebuild -create-xcframework \
    -framework "$WORK_DIR/fw_iphoneos_arm64/LoopyFFmpeg.framework" \
    -debug-symbols "$WORK_DIR/fw_iphoneos_arm64/LoopyFFmpeg.framework.dSYM" \
    -framework "$SIM_FAT_FW" \
    -debug-symbols "${SIM_FAT_FW}.dSYM" \
    -output "$OUT_XCFRAMEWORK"

echo "==> Done! Created $OUT_XCFRAMEWORK"
du -sh "$OUT_XCFRAMEWORK"
