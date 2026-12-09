HEAVY_LOCK_DIR="${HEAVY_LOCK_DIR:-$HOME/work/gtav/heavy.lock}"

heavy_lock() {
  [ -n "${HEAVY_LOCK_HELD:-}" ] && return 0
  local pid announced=""
  until mkdir "$HEAVY_LOCK_DIR" 2> /dev/null; do
    pid="$(sed -n 's/^pid //p' "$HEAVY_LOCK_DIR/owner" 2> /dev/null || true)"
    if [ -n "$pid" ] && ! kill -0 "$pid" 2> /dev/null; then
      rm -rf "$HEAVY_LOCK_DIR"
      continue
    fi
    if [ -z "$announced" ]; then
      echo "waiting for the heavy lock: $(head -1 "$HEAVY_LOCK_DIR/owner" 2> /dev/null || echo starting)" >&2
      announced=1
    fi
    sleep 5
  done
  printf '%s\npid %s\nsince %s\n' "$1" "$$" "$(date '+%m-%d %H:%M')" > "$HEAVY_LOCK_DIR/owner"
  export HEAVY_LOCK_HELD=1
  trap 'rm -rf "$HEAVY_LOCK_DIR"' EXIT
}
