#!/system/bin/sh
MODDIR=${0%/*}

(
  i=0
  while [ "$i" -lt 90 ]; do
    BOOT_DONE=$(getprop sys.boot_completed 2>/dev/null)
    [ -z "$BOOT_DONE" ] && BOOT_DONE=$(getprop dev.bootcomplete 2>/dev/null)
    if [ "$BOOT_DONE" = "1" ] && pm path android >/dev/null 2>&1; then
      break
    fi
    sleep 2
    i=$((i + 1))
  done

  BASE=/data/local/tmp/pico_quest_bridge
  mkdir -p "$BASE/logs" 2>/dev/null || true

  # Clear the boot-loop guard counter only when the system actually finished
  # booting; if we are looping, the counter must keep accumulating.
  if [ "$BOOT_DONE" = "1" ]; then
    printf '0\n' > "$BASE/boot_attempts" 2>/dev/null || true
    chmod 0644 "$BASE/boot_attempts" 2>/dev/null || true
  fi

  chmod 0771 /data/local/tmp 2>/dev/null || true
  chmod 1777 "$BASE" 2>/dev/null || true
  chmod 0777 "$BASE/logs" 2>/dev/null || true
  chcon -R u:object_r:system_file:s0 "$BASE" 2>/dev/null || true
  [ -f "$BASE/file_log_enabled" ] || printf '1\n' > "$BASE/file_log_enabled" 2>/dev/null || true
  chown 0:0 "$BASE/file_log_enabled" 2>/dev/null || true
  chmod 0644 "$BASE/file_log_enabled" 2>/dev/null || true
  for cfg in "$BASE/enabled_packages.json" "$BASE/all_packages.json"; do
    if [ -f "$cfg" ]; then
      chown 0:0 "$cfg" 2>/dev/null || true
      chmod 0644 "$cfg" 2>/dev/null || true
    fi
  done

  if [ -f "$MODDIR/PicoQuestBridge.apk" ]; then
    MOD_VC=$(grep -m1 '^versionCode=' "$MODDIR/module.prop" 2>/dev/null | cut -d= -f2 | tr -dc '0-9')
    INST_VC=""
    if pm path com.picoquest.bridge >/dev/null 2>&1; then
      INST_VC=$(dumpsys package com.picoquest.bridge 2>/dev/null | grep -m1 'versionCode=' | sed 's/.*versionCode=\([0-9]*\).*/\1/' | tr -dc '0-9')
    fi
    if [ -z "$INST_VC" ] || { [ -n "$MOD_VC" ] && [ "$INST_VC" -lt "$MOD_VC" ] 2>/dev/null; }; then
      APK="$MODDIR/PicoQuestBridge.apk"
      SIZE=$(stat -c%s "$APK" 2>/dev/null || wc -c < "$APK" 2>/dev/null | tr -dc '0-9')
      INSTALLED=0
      if [ -n "$SIZE" ] && [ "$SIZE" -gt 0 ] 2>/dev/null; then
        if pm install -r -S "$SIZE" < "$APK" >/dev/null 2>&1; then
          INSTALLED=1
        fi
      fi
      if [ "$INSTALLED" -ne 1 ]; then
        TMP_APK="/data/local/tmp/pqb_install.apk"
        if cp "$APK" "$TMP_APK" 2>/dev/null; then
          chmod 0644 "$TMP_APK" 2>/dev/null || true
          pm install -r "$TMP_APK" >/dev/null 2>&1 || true
          rm -f "$TMP_APK" 2>/dev/null || true
        fi
      fi
    fi
  fi
) &
