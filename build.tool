#!/bin/zsh
#
#  build.tool - AMDACP6xMic
#  Builds build/AMDACP6xMic.kext (x86_64) using the Command Line Tools SDK.
#

set -u
cd "$(dirname "$0")" || exit 1
ROOT="$(pwd)"
NAME="AMDACP6xMic"
SRC="$ROOT/$NAME"
FAMILY="$ROOT/IOAudioFamily"
BUILD="$ROOT/build"
OBJ="$BUILD/obj"
KEXT="$BUILD/$NAME.kext"

fail() {
    echo ""
    echo "BUILD FAILED: $1"
    echo ""
    exit 1
}

echo "=== $NAME build ==="

command -v xcrun >/dev/null 2>&1 || fail "xcrun not found (install Xcode or the Command Line Tools)"
CLANG="$(xcrun -f clang)"
CLANGXX="$(xcrun -f clang++)"
[ -x "$CLANGXX" ] || fail "clang++ not found"

SDK="$(xcrun --show-sdk-path)"
KHEADERS="$SDK/System/Library/Frameworks/Kernel.framework/Headers"
[ -d "$KHEADERS" ] || fail "Kernel.framework headers not found in $SDK"
[ -f "$SDK/usr/lib/libkmod.a" ] && [ -f "$SDK/usr/lib/libkmodc++.a" ] || fail "libkmod.a / libkmodc++.a not found in $SDK/usr/lib"

RESDIR="$("$CLANG" -print-resource-dir)/include"

COMMON=(
    -target x86_64-apple-macos11.0
    -mkernel
    -nostdinc
    -isystem "$KHEADERS"
    -isystem "$RESDIR"
    -DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT
    -O2 -g
)

AUDIO=(
    -DIOAUDIOFAMILY_SELF_BUILD
    -I"$FAMILY" -I"$FAMILY/PCMBlitterLib" -I"$SRC"
    -Wno-deprecated-declarations
)

DTORFLAG=()
if "$CLANGXX" -target x86_64-apple-macos11.0 -mkernel -mllvm -disable-atexit-based-global-dtor-lowering \
        -x c++ -fsyntax-only /dev/null >/dev/null 2>&1; then
    DTORFLAG=(-mllvm -disable-atexit-based-global-dtor-lowering)
fi

rm -rf "$BUILD"
mkdir -p "$OBJ" "$KEXT/Contents/MacOS" || fail "cannot create the build folder"

echo "Compiling IOAudioFamily (Apple, APSL 2.0)..."
for f in "$FAMILY"/*.cpp "$FAMILY"/PCMBlitterLib/*.cpp; do
    "$CLANGXX" "${COMMON[@]}" "${AUDIO[@]}" "${DTORFLAG[@]}" -fapple-kext -std=gnu++17 -fno-exceptions -fno-rtti \
        -include "$SRC/IOAudioFamilyCompat.h" -w \
        -c "$f" -o "$OBJ/family_$(basename "${f%.cpp}").o" || fail "compile error in $(basename "$f")"
done

echo "Compiling $NAME..."
for f in "$SRC"/*.cpp; do
    "$CLANGXX" "${COMMON[@]}" "${AUDIO[@]}" "${DTORFLAG[@]}" -fapple-kext -std=gnu++17 -fno-exceptions -fno-rtti \
        -include "$SRC/IOAudioFamilyCompat.h" -Wall -Wextra -Wno-unused-parameter -Wno-inconsistent-missing-override -Wno-#warnings \
        -c "$f" -o "$OBJ/drv_$(basename "${f%.cpp}").o" || fail "compile error in $(basename "$f")"
done

"$CLANG" "${COMMON[@]}" -Wall -std=gnu11 -c "$SRC/kmod_info.c" -o "$OBJ/kmod_info.o" || fail "compile error in kmod_info.c"

echo "Linking..."
CPPOBJS=("$OBJ"/family_*.o "$OBJ"/drv_*.o)
"$CLANGXX" -target x86_64-apple-macos11.0 -mkernel -nostdlib \
    -Xlinker -kext \
    -L"$SDK/usr/lib" \
    "${CPPOBJS[@]}" -lkmodc++ "$OBJ/kmod_info.o" -lkmod \
    -o "$KEXT/Contents/MacOS/$NAME" || fail "link error"

cp "$SRC/Info.plist" "$KEXT/Contents/Info.plist" || fail "cannot copy Info.plist"

echo "Checking..."
plutil -lint "$KEXT/Contents/Info.plist" >/dev/null || fail "Info.plist is not valid"
otool -h "$KEXT/Contents/MacOS/$NAME" | awk 'NR==4 {exit ($5 == 11) ? 0 : 1}' \
    || fail "binary is not a kext bundle (MH_KEXT_BUNDLE)"
if nm -u "$KEXT/Contents/MacOS/$NAME" | grep -q "___cxa_atexit"; then
    fail "binary needs __cxa_atexit, which the kernel does not export"
fi

echo "Building capture_test..."
"$CLANG" -arch x86_64 -mmacosx-version-min=11.0 -isysroot "$SDK" -fobjc-arc -O2 -Wall \
    -framework Foundation -framework AudioToolbox -framework CoreAudio \
    "$ROOT/tools/capture_test.m" -o "$BUILD/capture_test" || fail "compile error in capture_test.m"

rm -rf "$OBJ"
echo ""
echo "BUILD SUCCEEDED: $KEXT"
echo "                 $BUILD/capture_test"
