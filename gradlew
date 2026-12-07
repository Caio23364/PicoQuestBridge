#!/usr/bin/env sh
set -eu
GRADLE_VER="9.2.0"
GUH="${GRADLE_USER_HOME:-$HOME/.gradle}"
GRADLE_CMD=""
for d in "$GUH"/wrapper/dists/gradle-"$GRADLE_VER"-*/*/gradle-"$GRADLE_VER"/bin/gradle; do
    if [ -x "$d" ]; then
        GRADLE_CMD="$d"
        break
    fi
done
if [ -z "$GRADLE_CMD" ]; then
    GRADLE_CMD="gradle"
fi
exec "$GRADLE_CMD" "$@"
