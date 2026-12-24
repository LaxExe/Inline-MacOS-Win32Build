#!/usr/bin/env bash
# Fails if anything inside the app needs a newer macOS than Info.plist promises, or lacks one of the two chips.
set -euo pipefail
APP="$1"
MIN=$(/usr/libexec/PlistBuddy -c "Print :LSMinimumSystemVersion" "$APP/Contents/Info.plist")
COUNT=0; BAD=0
while IFS= read -r FILE; do
    file -b "$FILE" | grep -q 'Mach-O' || continue
    COUNT=$((COUNT + 1))
    ARCHS=$(lipo -archs "$FILE")
    for ARCH in arm64 x86_64; do
        case " $ARCHS " in *" $ARCH "*) ;; *) echo "missing $ARCH: ${FILE#"$APP"/}"; BAD=1; continue ;; esac
        NEEDS=$(otool -arch "$ARCH" -l "$FILE" | awk '/LC_BUILD_VERSION/ {b=1} /LC_VERSION_MIN_MACOSX/ {v=1} b && $1=="minos" {print $2; exit} v && $1=="version" {print $2; exit}')
        if [ "$(printf '%s\n%s\n' "$NEEDS" "$MIN" | sort -V | tail -1)" != "$MIN" ] && [ "$NEEDS" != "$MIN" ]; then
            echo "needs macOS $NEEDS, promised $MIN: ${FILE#"$APP"/} ($ARCH)"; BAD=1
        fi
        # Anything outside the app and the system would be missing on someone else's Mac.
        otool -arch "$ARCH" -L "$FILE" | tail -n +2 | awk '{print $1}' | grep -vE '^(@|/usr/lib/|/System/)' | sed "s|^|outside library in ${FILE#"$APP"/}: |" && BAD=1 || true
    done
done < <(find "$APP" -type f)
[ "$COUNT" -gt 3 ] || { echo "found only $COUNT binaries in $APP"; exit 1; }
[ "$BAD" = 0 ] && echo "All $COUNT binaries run on macOS $MIN or later, on Apple Silicon and Intel"
exit "$BAD"
