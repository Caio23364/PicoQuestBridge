#!/sbin/sh
SKIPUNZIP=0

ui_print "****************************************"
ui_print "       PicoQuestBridge v1.0.0           "
ui_print "  Meta Quest -> Pico Neo 3 Runtime      "
ui_print "****************************************"

if [ "$ARCH" != "arm64" ]; then
  abort "! Apenas dispositivos arm64-v8a são suportados."
fi

# App-facing runtime state in a world-traversable location (not /data/adb).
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

# Shims live in the Magisk /system/lib64 overlay so they land in the public
# linker namespace (u:object_r:system_lib_file:s0, 0644).
if [ -d "$MODPATH/system/lib64" ]; then
  chmod 0755 "$MODPATH/system/lib64"
  chmod 0644 "$MODPATH/system/lib64"/*.so 2>/dev/null || true
  chcon u:object_r:system_lib_file:s0 "$MODPATH/system/lib64"/*.so 2>/dev/null || true
fi

set_perm_recursive "$MODPATH" 0 0 0755 0644
set_perm_recursive "$MODPATH/zygisk" 0 0 0755 0644
set_perm_recursive "$MODPATH/system" 0 0 0755 0644
set_perm "$MODPATH/post-fs-data.sh" 0 0 0755
set_perm "$MODPATH/service.sh" 0 0 0755
