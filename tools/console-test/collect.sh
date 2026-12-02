#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"

NAME="${1:?usage: collect.sh NAME}"
check_console
RUN_DIR="$OUT_ROOT/$NAME"
mkdir -p "$RUN_DIR"
cp "$DEPLOYED_DIR/gtav.elf" "$RUN_DIR/"
if ftp_get "$SD_DIR/logs/gtav.log" "$RUN_DIR/gtav.log.part" 2>/dev/null; then
  mv -f "$RUN_DIR/gtav.log.part" "$RUN_DIR/gtav.log"
  ftp_del "$SD_DIR/logs/gtav.log"
else
  rm -f "$RUN_DIR/gtav.log.part"
  echo "warning: no gtav.log on the console" >&2
fi
for name in rex_crash.log rex_stderr.log rex_profile.log; do
  if ftp_get "$SD_DIR/logs/rex/$name" "$RUN_DIR/$name.part" 2>/dev/null; then
    mv -f "$RUN_DIR/$name.part" "$RUN_DIR/$name"
    ftp_del "$SD_DIR/logs/rex/$name"
  else
    rm -f "$RUN_DIR/$name.part"
  fi
done
if [[ -f "$RUN_DIR/gtav.log" ]] && grep -q "SWEEP" "$RUN_DIR/gtav.log"; then
  python3 "$CT_DIR/sweep_table.py" "$RUN_DIR/gtav.log"
fi
