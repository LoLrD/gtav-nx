#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
IMAGE=gtav-nx-build
WORK=gtav-nx-work
CHECKER=python:3.12-alpine

stop() {
  echo >&2
  printf '%s\n' "$@" >&2
  exit 1
}

if [ $# -lt 1 ] || [ $# -gt 2 ]; then
  cat >&2 <<'USAGE'
Builds GTA V for the Switch from your own game files.

  ./build.sh "/path/to/your game files" ["/path/for/the result"]

The first folder holds your two disc images and Title Update 27, or the game already unpacked
(docs/building-gtav.md, "Your game files"). Without a second folder the result goes to out/ here.
If the build stops, run the same command again: it goes on from where it was.
USAGE
  exit 2
fi

[ -d "$1" ] || stop "There is no such folder: $1" "Write the whole path in quotes, for example \"/home/you/GTA V\"."
GAME="$(cd "$1" && pwd -P)"
mkdir -p "${2:-$ROOT/out}" || stop "Could not make the folder for the result: ${2:-$ROOT/out}"
OUT="$(cd "${2:-$ROOT/out}" && pwd -P)"

command -v docker > /dev/null || stop "Docker is not installed. Install it, start it and run this command again:" \
  "  https://docs.docker.com/get-started/get-docker/"
if ! answer="$(docker version 2>&1 > /dev/null)"; then
  case "$answer" in
    *"permission denied"*) stop "Your user is not allowed to use Docker. Run this, then log out and in again:" \
      "  sudo usermod -aG docker $USER" ;;
    *) stop "Docker is installed but not running. Start it and run this command again." "Docker said: $answer" ;;
  esac
fi

window=()
[ ! -t 0 ] || [ ! -t 1 ] || window=(-it)

if [ -n "$(docker ps -q --filter "name=^$IMAGE\$")" ]; then
  echo "A build is already running, here it is:"
  docker attach "$IMAGE"
  exit
fi

free_kb() { df -Pk "$1" | awk 'NR == 2 {print $4}'; }
disk() { df -Pk "$1" | awk 'NR == 2 {print $1}'; }

docker_folder="$(docker info -f '{{.DockerRootDir}}')"
[ -d "$docker_folder" ] || docker_folder="$HOME"
same=0
[ "$(disk "$docker_folder")" != "$(disk "$OUT")" ] || same=1
ready=1
docker image inspect "$IMAGE" > /dev/null 2>&1 || ready=0

echo "Checking your game files and the free space..."
docker image inspect "$CHECKER" > /dev/null 2>&1 || docker pull -q "$CHECKER" > /dev/null ||
  stop "Could not download from Docker Hub. Check your internet connection and run the same command again."
folders=(--mount "type=bind,source=$ROOT,target=/src,readonly" --mount "type=bind,source=$GAME,target=/data,readonly"
  --mount "type=bind,source=$OUT,target=/out" --mount "type=volume,source=$WORK,target=/gtav-nx")
code=0
docker run --rm "${folders[@]}" -e PYTHONDONTWRITEBYTECODE=1 -e "DOCKER_FREE=$(( $(free_kb "$docker_folder") * 1024 ))" \
  -e "SAME_DISK=$same" -e "IMAGE_READY=$ready" \
  "$CHECKER" python3 /src/tools/docker/game_folder.py check /data /gtav-nx /out || code=$?
case "$code" in
  0) ;;
  125) stop "Docker could not open one of the folders:" "  $ROOT" "  $GAME" "  $OUT" \
    "In Docker Desktop, allow them in Settings > Resources > File sharing." ;;
  *) exit 1 ;;
esac

[ "$ready" = 1 ] || echo "Preparing the build tools. This happens once and takes 5 to 40 minutes."
docker build -t "$IMAGE" --build-arg "TARGETARCH=$(docker version -f '{{.Server.Arch}}')" "$ROOT/tools/docker" ||
  stop "Could not prepare the build tools. Check your internet connection and run the same command again:" \
    "it goes on from where it stopped."

echo "Building. The first time takes 1 to 3 hours. To stop, press Ctrl+C: the same command goes on later."
code=0
docker run --rm --init --name "$IMAGE" ${window[@]+"${window[@]}"} "${folders[@]}" -e JOBS -e "LOGS_NAME=$OUT/logs" \
  --entrypoint bash "$IMAGE" /src/tools/docker/build.sh sd || code=$?
[ "$code" = 0 ] || exit "$code"

cat <<DONE

Ready. Copy this folder to the root of your SD card:
  $OUT/sd/switch
Then start the game from the Homebrew Menu (docs/building-gtav.md, "Install").
DONE
