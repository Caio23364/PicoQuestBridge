#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
NDK_DIR="${ANDROID_NDK_HOME:-/opt/android-sdk/ndk/26.3.11579264}"
NM_BIN="$NDK_DIR/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-nm"
READELF_BIN="$NDK_DIR/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-readelf"
BUILD_NATIVE="$ROOT_DIR/native/build"
JNI_LIBS_DIR="$ROOT_DIR/app/src/main/jniLibs/arm64-v8a"
STAGE_DIR="$ROOT_DIR/dist/stage"
VERSION="0.0.9"
OUT_ZIP="$ROOT_DIR/PicoQuestBridge-v${VERSION}.zip"

OVRPORT_VERSION="${OVRPORT_VERSION:-3.3.0}"
OVRPORT_CACHE="$ROOT_DIR/.ovrport-cache"
OVRPORT_LIBS="${OVRPORT_LIBS:-}"

if [ -z "$OVRPORT_LIBS" ]; then
  for refroot in "$ROOT_DIR/refs" "$ROOT_DIR/../_refs"; do
    for cand in "$refroot/ovrport-libs/$OVRPORT_VERSION/lib/arm64-v8a" \
                "$refroot/ovrport-libs/extracted/lib/arm64-v8a"; do
      if [ -d "$cand" ]; then
        OVRPORT_LIBS="$cand"
        break 2
      fi
    done
  done
fi

if [ -z "$OVRPORT_LIBS" ]; then
  OVRPORT_LIBS="$OVRPORT_CACHE/$OVRPORT_VERSION/lib/arm64-v8a"
  if [ ! -d "$OVRPORT_LIBS" ]; then
    OVRPORT_URL="https://files.crx.moe/ovrport/tracker/releases/download/${OVRPORT_VERSION}/libraries.zip"
    echo "=== Baixando libs OVRPort $OVRPORT_VERSION de $OVRPORT_URL ==="
    mkdir -p "$OVRPORT_CACHE"
    curl -fsSL "$OVRPORT_URL" -o "$OVRPORT_CACHE/libraries-$OVRPORT_VERSION.zip"
    unzip -oq "$OVRPORT_CACHE/libraries-$OVRPORT_VERSION.zip" -d "$OVRPORT_CACHE/$OVRPORT_VERSION"
  fi
fi
if [ ! -d "$OVRPORT_LIBS" ]; then
  echo "ERRO: libs OVRPort não encontradas em $OVRPORT_LIBS (defina OVRPORT_LIBS)"
  exit 1
fi

echo "=== [1/4] Compilando bibliotecas nativas (arm64-v8a) ==="
cmake -S "$ROOT_DIR/native" \
  -B "$BUILD_NATIVE" \
  -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$NDK_DIR/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a \
  -DANDROID_PLATFORM=android-29 \
  -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD_NATIVE" -j"$(nproc)"

echo "=== [2/4] Verificando símbolos indefinidos (nm -D -u) ==="
for lib in libzygisk_pico_quest.so libpico_vrapi_shim.so; do
  echo "--- $lib ---"
  "$NM_BIN" -D -u "$BUILD_NATIVE/$lib" | head -n 20 || true
done

echo "=== [3/4] Preparando shims OVRPort 3.3.0 + PicoXR (corrigindo SONAMEs) e compilando APK ==="
rm -rf "$JNI_LIBS_DIR"
mkdir -p "$JNI_LIBS_DIR"

NEEDED_MAP=(
  "libopenxr_loader.so=libpqb_ovrport_openxr.so"
  "libopenxr_loader_pico.so=libpqb_openxr_pico.so"
  "libovrplatformloader.so=libpqb_ovrplatform.so"
  "libovrplatformloader_meta.so=libpqb_ovrplatform_meta.so"
  "libovrplatformloader_meta_q1.so=libpqb_ovrplatform_meta_q1.so"
  "libpxrplatformloader.so=libpqb_pxrplatform.so"
  "libvrapi.so=libpico_vrapi_shim.so"
  "libpxr_api.so=libpqb_pxr_api.so"
)

stage_shim() {
  local src="$1" dest="$2"
  cp "$OVRPORT_LIBS/$src" "$JNI_LIBS_DIR/$dest"
  python3 "$ROOT_DIR/tools/patch_soname.py" "$JNI_LIBS_DIR/$dest" "$dest" "${NEEDED_MAP[@]}"
}

stage_shim libopenxr_loader.so libpqb_ovrport_openxr.so
stage_shim libopenxr_loader_pico.so libpqb_openxr_pico.so
stage_shim libovrplatformloader.so libpqb_ovrplatform.so
stage_shim libovrplatformloader_meta.so libpqb_ovrplatform_meta.so
stage_shim libovrplatformloader_meta_q1.so libpqb_ovrplatform_meta_q1.so
stage_shim libpxrplatformloader.so libpqb_pxrplatform.so
stage_shim libOVRPlugin.so libpqb_ovrplugin.so

cp "$BUILD_NATIVE/libpico_vrapi_shim.so" "$JNI_LIBS_DIR/libpico_vrapi_shim.so"
python3 "$ROOT_DIR/tools/patch_soname.py" "$JNI_LIBS_DIR/libpico_vrapi_shim.so" libpico_vrapi_shim.so "${NEEDED_MAP[@]}"

HELPER_DEX="$ROOT_DIR/dist/pico_helpers.dex"
python3 "$ROOT_DIR/tools/build_helpers.py" "$ROOT_DIR/tools/helpers_src" "$HELPER_DEX"
cp "$ROOT_DIR/native/vrapi_shim/libpxr_api.so" "$JNI_LIBS_DIR/libpqb_pxr_api.so"
python3 "$ROOT_DIR/tools/patch_soname.py" "$JNI_LIBS_DIR/libpqb_pxr_api.so" libpqb_pxr_api.so

echo "--- Validando SONAME único de cada biblioteca em jniLibs ---"
for f in "$JNI_LIBS_DIR"/*.so; do
  echo "$(basename "$f"): $("$READELF_BIN" -d "$f" | grep SONAME | tr -s ' ')"
done

cd "$ROOT_DIR"
gradle assembleRelease

APK_PATH="$ROOT_DIR/app/build/outputs/apk/release/app-release.apk"
if [ ! -f "$APK_PATH" ]; then
  echo "ERRO: APK não encontrado em $APK_PATH"
  exit 1
fi

echo "=== [4/4] Empacotando módulo Magisk/KernelSU com overlay /system/lib64 (+ zygisk) ==="
rm -rf "$STAGE_DIR" "$OUT_ZIP"
mkdir -p "$STAGE_DIR/zygisk" "$STAGE_DIR/system/lib64" "$STAGE_DIR/system/framework" "$STAGE_DIR/system/etc"

cp -r "$ROOT_DIR/magisk/"* "$STAGE_DIR/"
cp "$BUILD_NATIVE/libzygisk_pico_quest.so" "$STAGE_DIR/zygisk/arm64-v8a.so"
cp "$APK_PATH" "$STAGE_DIR/PicoQuestBridge.apk"
cp "$APK_PATH" "$ROOT_DIR/PicoQuestBridge-v${VERSION}.apk"

cp "$JNI_LIBS_DIR"/*.so "$STAGE_DIR/system/lib64/"
chmod 0644 "$STAGE_DIR/system/lib64"/*.so
cp "$HELPER_DEX" "$STAGE_DIR/system/framework/pico_quest_helpers.dex"
chmod 0644 "$STAGE_DIR/system/framework/pico_quest_helpers.dex"

cd "$STAGE_DIR"
zip -r9 "$OUT_ZIP" .

echo "=== Concluído: $OUT_ZIP e $ROOT_DIR/PicoQuestBridge-v${VERSION}.apk ==="
