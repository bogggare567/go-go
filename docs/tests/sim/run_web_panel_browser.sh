#!/usr/bin/env bash
# Runs mock HTTP server + real Chrome panel check. Invoke under the caller's browser lock, e.g.:
#   timeout 160 flock -w 90 /tmp/soundkorb-browser.lock bash docs/tests/sim/run_web_panel_browser.sh <repo_root> <extracted.html> <tag> <work_dir>
set -u
REPO="$1"
HTML="$2"
TAG="$3"
WORK="$4"
SIM_DIR="$REPO/docs/tests/sim"
mkdir -p "$WORK"
python3 "$SIM_DIR/extract_web_html.py" --font "$REPO/web_font.h" "$WORK/font.css" >/dev/null

POSTLOG="$WORK/post-$TAG.json"
PORTFILE="$WORK/port-$TAG.txt"
rm -f "$PORTFILE"

python3 "$SIM_DIR/mock_web_panel.py" --config "$REPO/config.h" --html "$HTML" --css "$WORK/font.css" --post-log "$POSTLOG" --port-file "$PORTFILE" &
MPID=$!
cleanup() {
  kill "$MPID" 2>/dev/null || true
  wait "$MPID" 2>/dev/null || true
}
trap cleanup EXIT

for i in $(seq 1 50); do
  [ -s "$PORTFILE" ] && break
  sleep 0.1
done
[ -s "$PORTFILE" ] || { echo "mock server failed to start" >&2; exit 2; }
PORT=$(cat "$PORTFILE")
node "$SIM_DIR/web_panel_browser.mjs" --url "http://127.0.0.1:${PORT}" --tag "$TAG" --postLog "$POSTLOG" --outDir "$WORK"
rc=$?
if [ $rc -eq 0 ]; then
  python3 "$SIM_DIR/web_panel_contrast.py" "$WORK/webpanel-$TAG-dom.json" "$WORK/webpanel-$TAG-metrics.json"
  rc=$?
fi
exit $rc
