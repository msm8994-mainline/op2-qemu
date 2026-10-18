#!/bin/sh
# Build cube.apk (a spinning lit cube in GLES 2) without Gradle: javac, d8,
# aapt2 and apksigner from the Android SDK, signed with the debug key.
#   SDK=dir (default ~/Android/Sdk), OUT=dir (default wt/gpu-work/cube)
set -e
SRC=$(cd "$(dirname "$0")" && pwd)
SDK=${SDK:-$HOME/Android/Sdk}
BT=$SDK/build-tools/$(ls "$SDK/build-tools" | sort -V | tail -1)
JAR=$SDK/platforms/$(ls "$SDK/platforms" | sort -V | tail -1)/android.jar
OUT=${OUT:-$SRC/../../../wt/gpu-work/cube}
rm -rf "$OUT"
mkdir -p "$OUT/classes" "$OUT/dex"
javac -source 8 -target 8 -nowarn -bootclasspath "$JAR" -d "$OUT/classes" \
    $(find "$SRC/src" -name '*.java')
"$BT/d8" --min-api 23 --lib "$JAR" --output "$OUT/dex" \
    $(find "$OUT/classes" -name '*.class')
"$BT/aapt2" link --manifest "$SRC/AndroidManifest.xml" -I "$JAR" \
    -o "$OUT/cube-unsigned.apk"
(cd "$OUT/dex" && zip -q "$OUT/cube-unsigned.apk" classes.dex)
"$BT/zipalign" -f 4 "$OUT/cube-unsigned.apk" "$OUT/cube-aligned.apk"
KS=$HOME/.android/debug.keystore
[ -f "$KS" ] || keytool -genkeypair -keystore "$KS" -storepass android \
    -alias androiddebugkey -keypass android -keyalg RSA -validity 10000 \
    -dname "CN=Android Debug,O=Android,C=US"
"$BT/apksigner" sign --ks "$KS" --ks-pass pass:android \
    --out "$OUT/cube.apk" "$OUT/cube-aligned.apk"
echo "$OUT/cube.apk"
