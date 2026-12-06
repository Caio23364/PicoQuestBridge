#!/system/bin/sh
MODDIR=${0%/*}

BASE=/data/local/tmp/pico_quest_bridge
LEGACY=/data/adb/pico_quest_bridge

mkdir -p "$BASE/logs" 2>/dev/null || true

chmod 0771 /data/local/tmp 2>/dev/null || true
chmod 1777 "$BASE" 2>/dev/null || true
chmod 0777 "$BASE/logs" 2>/dev/null || true

chcon -R u:object_r:system_file:s0 "$BASE" 2>/dev/null || true

if [ ! -f "$BASE/enabled_packages.json" ] && [ -f "$LEGACY/enabled_packages.json" ]; then
  cp "$LEGACY/enabled_packages.json" "$BASE/enabled_packages.json" 2>/dev/null || true
fi
if [ ! -f "$BASE/file_log_enabled" ]; then
  if [ -f "$LEGACY/file_log_enabled" ]; then
    cp "$LEGACY/file_log_enabled" "$BASE/file_log_enabled" 2>/dev/null || true
  else
    printf '1\n' > "$BASE/file_log_enabled" 2>/dev/null || true
  fi
fi
if [ ! -f "$BASE/lib_dir.txt" ] && [ -f "$LEGACY/lib_dir.txt" ]; then
  cp "$LEGACY/lib_dir.txt" "$BASE/lib_dir.txt" 2>/dev/null || true
fi

chown 0:0 "$BASE/enabled_packages.json" "$BASE/file_log_enabled" "$BASE/lib_dir.txt" 2>/dev/null || true
chmod 0644 "$BASE/file_log_enabled" 2>/dev/null || true
if [ -f "$BASE/enabled_packages.json" ]; then
  chmod 0644 "$BASE/enabled_packages.json" 2>/dev/null || true
fi
if [ -f "$BASE/lib_dir.txt" ]; then
  chmod 0644 "$BASE/lib_dir.txt" 2>/dev/null || true
fi

SYSLIB="$MODDIR/system/lib64"
if [ -d "$SYSLIB" ]; then
  chmod 0755 "$SYSLIB" 2>/dev/null || true
  chmod 0644 "$SYSLIB"/*.so 2>/dev/null || true
  chcon u:object_r:system_lib_file:s0 "$SYSLIB"/*.so 2>/dev/null || true
fi

PUBLIC_LIBS="$MODDIR/system/etc/public.libraries.txt"
if [ -f "$PUBLIC_LIBS" ]; then
  if ! grep -qxF "libc.so" "$PUBLIC_LIBS" 2>/dev/null; then
    rm -f "$PUBLIC_LIBS" 2>/dev/null || true
  else
    chmod 0644 "$PUBLIC_LIBS" 2>/dev/null || true
    chown 0:0 "$PUBLIC_LIBS" 2>/dev/null || true
    chcon u:object_r:system_file:s0 "$PUBLIC_LIBS" 2>/dev/null || true
  fi
fi

HELPER_DEX="$MODDIR/system/framework/pico_quest_helpers.dex"
if [ -f "$HELPER_DEX" ]; then
  chmod 0644 "$HELPER_DEX" 2>/dev/null || true
  chown 0:0 "$HELPER_DEX" 2>/dev/null || true
  chcon u:object_r:system_file:s0 "$HELPER_DEX" 2>/dev/null || true
fi

exit 0
