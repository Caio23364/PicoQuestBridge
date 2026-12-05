#!/system/bin/sh

# /data/adb is 0700 (u:object_r:adb_data_file:s0) and cannot be traversed by
# untrusted_app or Xposed hooks. All app-facing state lives in
# /data/local/tmp/pico_quest_bridge with a world-traversable chain and a public
# SELinux label so sandboxed processes can read config and write logs.
BASE=/data/local/tmp/pico_quest_bridge
LEGACY=/data/adb/pico_quest_bridge

mkdir -p "$BASE/logs" 2>/dev/null || true

# Make every ancestor traversable (+x) for untrusted_app.
# The directory is sticky (1777) so unprivileged apps can traverse/read but
# cannot unlink or replace the root-owned config and flag files inside it.
chmod 0771 /data/local/tmp 2>/dev/null || true
chmod 1777 "$BASE" 2>/dev/null || true
chmod 0777 "$BASE/logs" 2>/dev/null || true

# system_file is reachable from the public app domains, unlike adb_data_file.
# Fall back silently on ROMs without matching policy.
chcon -R u:object_r:system_file:s0 "$BASE" 2>/dev/null || true

# Seed defaults from the legacy location on first boot after an upgrade.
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

# Config and flag files are consumed by the privileged Zygisk companion and by
# the Xposed hook. They must stay read-only for every app: 0644, root owned.
chown 0:0 "$BASE/enabled_packages.json" "$BASE/file_log_enabled" "$BASE/lib_dir.txt" 2>/dev/null || true
chmod 0644 "$BASE/file_log_enabled" 2>/dev/null || true
if [ -f "$BASE/enabled_packages.json" ]; then
  chmod 0644 "$BASE/enabled_packages.json" 2>/dev/null || true
fi
if [ -f "$BASE/lib_dir.txt" ]; then
  chmod 0644 "$BASE/lib_dir.txt" 2>/dev/null || true
fi

# Keep the shims installed under /system/lib64 at their public label and mode
# so they stay loadable from the public linker namespace.
SYSLIB="$MODDIR/system/lib64"
if [ -d "$SYSLIB" ]; then
  chmod 0755 "$SYSLIB" 2>/dev/null || true
  chmod 0644 "$SYSLIB"/*.so 2>/dev/null || true
  chcon u:object_r:system_lib_file:s0 "$SYSLIB"/*.so 2>/dev/null || true
fi

exit 0
