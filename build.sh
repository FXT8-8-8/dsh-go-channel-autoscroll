#!/bin/sh
# dsh-go 渠道自动定位 LSPosed 模块构建脚本
set -e

BASE=$(cd "$(dirname "$0")" && pwd)
TOOLS=/root/workspace/tools
OUT="$BASE/../安装包"
mkdir -p "$OUT" "$BASE/build/classes" "$BASE/build/dex" "$BASE/build/res"

ANDROID_JAR="$TOOLS/android-13.jar"
XPOSED_JAR="$TOOLS/xposed-api-82.jar"
R8_JAR="$TOOLS/r8.jar"
KEYSTORE="$BASE/build/debug.jks"

echo "[1/7] javac 编译 ..."
find "$BASE/src/main/java" -name '*.java' > "$BASE/build/sources.txt"
javac -source 17 -target 17 \
  -classpath "$ANDROID_JAR:$XPOSED_JAR" \
  -d "$BASE/build/classes" @"$BASE/build/sources.txt"

echo "[2/7] d8 转 dex ..."
java -cp "$R8_JAR" com.android.tools.r8.D8 \
  --release --min-api 28 \
  --lib "$ANDROID_JAR" \
  --output "$BASE/build/dex" \
  $(find "$BASE/build/classes" -name '*.class')

echo "[2.5/7] 编译 Dart AOT hook native so ..."
NDK=/root/workspace/android-ndk-r27c/toolchains/llvm/prebuilt/linux-x86_64
if [ -d "$NDK" ]; then
  SYSROOT=$NDK/sysroot
  RT=$NDK/lib/clang/18/lib/linux/libclang_rt.builtins-aarch64-android.a
  mkdir -p "$BASE/build/lib/arm64-v8a"
  clang-18 --target=aarch64-linux-android28 --sysroot="$SYSROOT" -shared -fPIC -O2 \
    -fno-stack-protector -nostdlib -o "$BASE/build/lib/arm64-v8a/libdart_hook.so" \
    "$BASE/src/main/cpp/dart_hook.c" "$BASE/src/main/cpp/dart_hook_asm.S" \
    "$BASE/src/main/cpp/dart_probe.S" \
    -I"$SYSROOT/usr/include" \
    "$SYSROOT/usr/lib/aarch64-linux-android/28/crtbegin_so.o" \
    "$SYSROOT/usr/lib/aarch64-linux-android/28/crtend_so.o" \
    -Wl,-z,now -Wl,-Bsymbolic "$RT" -lc -ldl -lm -llog
  echo "native so: $(ls -lh $BASE/build/lib/arm64-v8a/libdart_hook.so | awk '{print $5}')"
else
  echo "NDK not found, skip native so"
fi

echo "[3/7] 生成签名密钥 ..."
if [ ! -f "$KEYSTORE" ]; then
  keytool -genkeypair -keystore "$KEYSTORE" -storepass dshgo123 -keypass dshgo123 \
    -alias dshgo -keyalg RSA -keysize 2048 -validity 10000 \
    -dname "CN=dshgo-channel-autoscroll, OU=dshgo, O=dshgo, L=NA, ST=NA, C=CN" >/dev/null 2>&1
fi

echo "[4/7] aapt2 编译资源 ..."
aapt2 compile --dir "$BASE/src/main/res" -o "$BASE/build/res/resources.zip"

echo "[5/7] aapt2 链接打包 ..."
UNSIGNED="$BASE/build/unsigned.apk"
aapt2 link \
  -I "$ANDROID_JAR" \
  --manifest "$BASE/src/main/AndroidManifest.xml" \
  -A "$BASE/src/main/assets" \
  --java "$BASE/build/gen" \
  --min-sdk-version 28 --target-sdk-version 34 \
  -o "$UNSIGNED" \
  "$BASE/build/res/resources.zip"
(cd "$BASE/build/dex" && zip -q "$UNSIGNED" classes.dex)
# 加入 native so
if [ -f "$BASE/build/lib/arm64-v8a/libdart_hook.so" ]; then
  (cd "$BASE/build" && zip -q "$UNSIGNED" lib/arm64-v8a/libdart_hook.so)
fi

echo "[6/7] zipalign ..."
ALIGNED="$BASE/build/aligned.apk"
zipalign -f -p 4 "$UNSIGNED" "$ALIGNED"

echo "[7/7] apksigner 签名 ..."
FINAL="$OUT/dshgo_channel_autoscroll_2.3.3_$(date +%Y%m%d-%H%M%S)_api28.apk"
apksigner sign --ks "$KEYSTORE" --ks-pass pass:dshgo123 --key-pass pass:dshgo123 \
  --v1-signing-enabled true --v2-signing-enabled true --v3-signing-enabled true \
  --out "$FINAL" "$ALIGNED"

echo "=== 产物 ==="
ls -lh "$FINAL"
apksigner verify --verbose "$FINAL" 2>&1 | head -8
echo "=== 清单核对 ==="
aapt dump xmltree "$FINAL" AndroidManifest.xml 2>&1 | grep -E 'xposed|icon|label' | head -10
echo "=== assets ==="
unzip -l "$FINAL" | grep -E 'assets|classes|resources' | head -10
echo "BUILD_OK: $FINAL"
