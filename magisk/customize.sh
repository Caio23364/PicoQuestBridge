#!/sbin/sh
SKIPUNZIP=0

ui_print "****************************************"
ui_print "       PicoQuestBridge v0.0.27          "
ui_print "  Meta Quest -> Pico Neo 3 Runtime      "
ui_print "  Author: caiow                         "
ui_print "****************************************"

if [ "$ARCH" != "arm64" ]; then
  abort "! Only arm64-v8a devices are supported."
fi

BASE=/data/local/tmp/pico_quest_bridge

get_prop_lc() {
  getprop "$1" 2>/dev/null | tr '[:upper:]' '[:lower:]' | tr -d '\r\n'
}

PICO_MFR="$(get_prop_lc ro.product.manufacturer)"
PICO_BRAND="$(get_prop_lc ro.product.brand)"
PICO_MODEL="$(get_prop_lc ro.product.model)"
PICO_DEVICE="$(get_prop_lc ro.product.device)"
PICO_NAME="$(get_prop_lc ro.product.name)"
PICO_PROD="$(get_prop_lc ro.build.product)"

ui_print "- Device: manufacturer=$PICO_MFR brand=$PICO_BRAND model=$PICO_MODEL device=$PICO_DEVICE"

IS_PICO_SYSTEM=0
case "$PICO_MFR $PICO_BRAND" in
  *pico*|*bytedance*) IS_PICO_SYSTEM=1 ;;
esac

PICO_MODEL_NAME=""
case "$PICO_MODEL $PICO_DEVICE $PICO_NAME $PICO_PROD" in
  *"pico 4 ultra"*|*a9210*) PICO_MODEL_NAME="Pico 4 Ultra" ;;
  *"pico 4 pro"*|*"pico 4"*|*pico4*|*a8110*|*a8150*) PICO_MODEL_NAME="Pico 4 / 4 Pro" ;;
  *"pico neo 3"*|*"pico neo3"*|*"neo 3"*|*neo3*|*a7h10*|*a7110*) PICO_MODEL_NAME="Pico Neo 3" ;;
esac

ALLOW_UNTRUSTED=0
if [ -f "$BASE/allow_untrusted" ] || [ "${PQB_ALLOW_UNTRUSTED:-0}" = "1" ]; then
  ALLOW_UNTRUSTED=1
fi

if [ "$IS_PICO_SYSTEM" = "1" ] && [ -n "$PICO_MODEL_NAME" ]; then
  ui_print "- Verified Pico system: $PICO_MODEL_NAME"
elif [ "$ALLOW_UNTRUSTED" = "1" ]; then
  ui_print "! WARNING: Unverified/untrusted device allowed via allow_untrusted"
else
  ui_print "! Unsupported or non-Pico system detected."
  ui_print "! Supported devices: Pico 4 Ultra, Pico 4 / 4 Pro, Pico Neo 3"
  ui_print "! To bypass this check: touch $BASE/allow_untrusted"
  abort "! Installation aborted: not a verified Pico system."
fi
mkdir -p "$BASE/logs"
chmod 0771 /data/local/tmp 2>/dev/null || true
chmod 1777 "$BASE" 2>/dev/null || true
chmod 0777 "$BASE/logs" 2>/dev/null || true
chcon -R u:object_r:system_file:s0 "$BASE" 2>/dev/null || true
if [ ! -f "$BASE/file_log_enabled" ]; then
  printf '1\n' > "$BASE/file_log_enabled"
fi
chmod 0644 "$BASE/file_log_enabled" 2>/dev/null || true

PQB_LIBS="libpqb_openxr_pico.so
libpqb_ovrport_openxr.so
libpqb_ovrplugin.so
libpqb_ovrplatform.so
libpqb_ovrplatform_meta.so
libpqb_ovrplatform_meta_q1.so
libpqb_pxrplatform.so
libpico_vrapi_shim.so
libpqb_pxr_api.so"

check_public_src() {
  [ -n "$1" ] && [ -f "$1" ] && grep -qxF "libc.so" "$1" 2>/dev/null
}

PUBLIC_SRC=""
MAGISK_PATH="$(magisk --path 2>/dev/null | tr -d '\r\n')"
if [ -n "$MAGISK_PATH" ]; then
  for cand in \
    "$MAGISK_PATH/.magisk/mirror/system/etc/public.libraries.txt" \
    "$MAGISK_PATH/.magisk/mirror/system_root/system/etc/public.libraries.txt"; do
    if check_public_src "$cand"; then
      PUBLIC_SRC="$cand"
      break
    fi
  done
fi

if [ -z "$PUBLIC_SRC" ]; then
  for cand in \
    /sbin/.magisk/mirror/system/etc/public.libraries.txt \
    /sbin/.magisk/mirror/system_root/system/etc/public.libraries.txt \
    /debug_ramdisk/.magisk/mirror/system/etc/public.libraries.txt \
    /debug_ramdisk/.magisk/mirror/system_root/system/etc/public.libraries.txt \
    /system_root/system/etc/public.libraries.txt \
    /system/etc/public.libraries.txt; do
    if check_public_src "$cand"; then
      PUBLIC_SRC="$cand"
      break
    fi
  done
fi

PUBLIC_DST="$MODPATH/system/etc/public.libraries.txt"
mkdir -p "$MODPATH/system/etc"

if [ -n "$PUBLIC_SRC" ]; then
  grep -vE '^(libpqb_[^[:space:]]+|libpico_vrapi_shim\.so|libpico_openxr_layer\.so|libpxr_api\.so)([[:space:]]|$)' "$PUBLIC_SRC" > "$PUBLIC_DST"
  printf '\n' >> "$PUBLIC_DST"
else
  abort "! Original /system/etc/public.libraries.txt is invalid or not found."
fi

if ! grep -qxF "libc.so" "$PUBLIC_DST" 2>/dev/null; then
  rm -f "$PUBLIC_DST"
  abort "! Failed to preserve libc.so in public.libraries.txt."
fi

for lib in $PQB_LIBS; do
  if [ -f "$MODPATH/system/lib64/$lib" ]; then
    if ! grep -qE "^${lib}([[:space:]]|$)" "$PUBLIC_DST" 2>/dev/null; then
      printf '%s 64\n' "$lib" >> "$PUBLIC_DST"
      ui_print "- public.libraries.txt += $lib 64"
    fi
  fi
done

if [ -d "$MODPATH/system/lib64" ]; then
  for entry in "$MODPATH/system/lib64"/*.so; do
    [ -e "$entry" ] || [ -L "$entry" ] || continue
    name="$(basename "$entry")"
    if [ "$name" = "libpxr_api.so" ]; then
      rm -f "$entry" 2>/dev/null || true
      continue
    fi
    if ! grep -qE "^${name}([[:space:]]|$)" "$PUBLIC_DST" 2>/dev/null; then
      printf '%s 64\n' "$name" >> "$PUBLIC_DST"
      ui_print "- public.libraries.txt += $name 64"
    fi
  done
fi

set_perm_recursive "$MODPATH" 0 0 0755 0644
set_perm_recursive "$MODPATH/zygisk" 0 0 0755 0644
set_perm_recursive "$MODPATH/system" 0 0 0755 0644
set_perm "$PUBLIC_DST" 0 0 0644 u:object_r:system_file:s0

if [ -d "$MODPATH/system/lib64" ]; then
  for so in "$MODPATH/system/lib64"/*.so; do
    [ -e "$so" ] || continue
    set_perm "$so" 0 0 0644 u:object_r:system_lib_file:s0
  done
fi

if [ -f "$MODPATH/system/framework/pico_quest_helpers.dex" ]; then
  set_perm "$MODPATH/system/framework/pico_quest_helpers.dex" 0 0 0644 u:object_r:system_file:s0
  ui_print "- pico_quest_helpers.dex installed in /system/framework"
fi

set_perm "$MODPATH/post-fs-data.sh" 0 0 0755
set_perm "$MODPATH/service.sh" 0 0 0755
