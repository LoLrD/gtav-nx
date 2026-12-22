HEAVY_LOCK_DIR="${HEAVY_LOCK_DIR:-$HOME/work/gtav/heavy.lock}"
HEAVY_QUEUE_DIR="${HEAVY_QUEUE_DIR:-$HOME/work/gtav/heavy.queue}"
HEAVY_TOOLS="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

heavy_first_in_queue() {
  local ticket
  for ticket in $(ls "$HEAVY_QUEUE_DIR" 2>/dev/null | sort); do
    if kill -0 "${ticket##*-}" 2> /dev/null; then
      [ "$ticket" = "$1" ]
      return
    fi
    rm -f "$HEAVY_QUEUE_DIR/$ticket"
  done
  return 1
}

heavy_mine() {
  local label pid=""
  { read -r label && read -r pid; } 2> /dev/null < "$HEAVY_LOCK_DIR/owner" || true
  [ "$pid" = "pid $$" ]
}

heavy_unlock() {
  if [ -f "$HEAVY_LOCK_DIR/stall" ]; then cat "$HEAVY_LOCK_DIR/stall" >&2; fi
  kill "$HEAVY_WATCH" 2> /dev/null || true
  while heavy_mine && kill -0 "$HEAVY_WATCH" 2> /dev/null; do sleep 0.1 || true; done
  if heavy_mine; then rm -rf "$HEAVY_LOCK_DIR"; fi
}

heavy_lock() {
  [ -n "${HEAVY_LOCK_HELD:-}" ] && return 0
  local pid watch ticket announced=""
  mkdir -p "$HEAVY_QUEUE_DIR"
  ticket="$(perl -MTime::HiRes=time -e 'printf "%019.0f", time * 1e9')-$$"
  case " $1 " in *" port "*) ticket="0$ticket" ;; *) ticket="1$ticket" ;; esac
  printf '%s\n' "$1" > "$HEAVY_QUEUE_DIR/$ticket"
  until heavy_first_in_queue "$ticket" && mkdir "$HEAVY_LOCK_DIR" 2> /dev/null; do
    pid="$(sed -n 's/^pid //p' "$HEAVY_LOCK_DIR/owner" 2> /dev/null || true)"
    watch="$(sed -n 's/^watch //p' "$HEAVY_LOCK_DIR/owner" 2> /dev/null || true)"
    if [ -n "$pid" ] && ! kill -0 "$pid" 2> /dev/null && ! kill -0 "${watch:-$pid}" 2> /dev/null; then
      rm -rf "$HEAVY_LOCK_DIR"
      continue
    fi
    if [ -z "$announced" ]; then
      echo "waiting for the heavy lock: $(head -1 "$HEAVY_LOCK_DIR/owner" 2> /dev/null || echo "the queue")" >&2
      announced=1
    fi
    sleep 2
  done
  rm -f "$HEAVY_QUEUE_DIR/$ticket"
  printf '%s\npid %s\nsince %s\n' "$1" "$$" "$(date '+%m-%d %H:%M')" > "$HEAVY_LOCK_DIR/owner"
  HEAVY_WATCH=""
  trap heavy_unlock EXIT
  export HEAVY_LOCK_HELD=1 HEAVY_JOB="$ticket" PATH="$HEAVY_TOOLS/heavy_docker:$PATH"
  HEAVY_WATCH="$(python3 "$HEAVY_TOOLS/heavy_watch.py" "$$" "$HEAVY_LOCK_DIR" "$ticket" "$1" < /dev/null)"
  echo "watch $HEAVY_WATCH" >> "$HEAVY_LOCK_DIR/owner"
}
