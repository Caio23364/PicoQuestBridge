#!/sbin/sh
SKIPUNZIP=0

ui_print "****************************************"
ui_print "       PicoQuestBridge v0.0.19          "
ui_print "  Meta Quest -> Pico Neo 3 Runtime      "
ui_print "  Author: caiow                         "
ui_print "****************************************"

if [ "$ARCH" != "arm64" ]; then
  abort "! Only arm64-v8a devices are supported."
fi

BASE=/data/local/tmp/pico_quest_bridge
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
libpqb_pxr_api.so
libpico_openxr_layer.so"

PUBLIC_SRC=""
for cand in \
  /sbin/.magisk/mirror/system/etc/public.libraries.txt \
  /sbin/.magisk/mirror/system_root/system/etc/public.libraries.txt \
  /debug_ramdisk/.magisk/mirror/system/etc/public.libraries.txt \
  /system_root/system/etc/public.libraries.txt \
  /system/etc/public.libraries.txt; do
  if [ -f "$cand" ] && grep -qxF "libc.so" "$cand" 2>/dev/null; then
    PUBLIC_SRC="$cand"
    break
  fi
done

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
