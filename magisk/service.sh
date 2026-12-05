#!/system/bin/sh
MODDIR=${0%/*}

(
  # Wait up to 120s for boot + PackageManager readiness without ever blocking boot
  i=0
  while [ "$i" -lt 60 ]; do
    if [ "$(getprop sys.boot_completed)" = "1" ] && pm path android >/dev/null 2>&1; then
      break
    fi
    sleep 2
    i=$((i + 1))
  done

  # Re-assert the public, traversable runtime dir after every boot.
  BASE=/data/local/tmp/pico_quest_bridge
  mkdir -p "$BASE/logs" 2>/dev/null || true
  chmod 0771 /data/local/tmp 2>/dev/null || true
  chmod 1777 "$BASE" 2>/dev/null || true
  chmod 0777 "$BASE/logs" 2>/dev/null || true
  chcon -R u:object_r:system_file:s0 "$BASE" 2>/dev/null || true
  [ -f "$BASE/file_log_enabled" ] || printf '1\n' > "$BASE/file_log_enabled" 2>/dev/null || true
  chown 0:0 "$BASE/file_log_enabled" 2>/dev/null || true
  chmod 0644 "$BASE/file_log_enabled" 2>/dev/null || true
  if [ -f "$BASE/enabled_packages.json" ]; then
    chown 0:0 "$BASE/enabled_packages.json" 2>/dev/null || true
    chmod 0644 "$BASE/enabled_packages.json" 2>/dev/null || true
  fi

  if [ -f "$MODDIR/PicoQuestBridge.apk" ] && ! pm path com.picoquest.bridge >/dev/null 2>&1; then
    pm install -r "$MODDIR/PicoQuestBridge.apk" >/dev/null 2>&1 || true
  fi
) &
