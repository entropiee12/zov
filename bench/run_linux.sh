#!/usr/bin/env bash
set -euo pipefail

RUN_COUNT="${RUN_COUNT:-9}"
TOOL_DIR="${RUNNER_TEMP:-${TMPDIR:-/tmp}}/zov-benchmark-tools"
REPORT="${REPORT:-${RUNNER_TEMP:-${TMPDIR:-/tmp}}/zov-benchmark-report.md}"

sudo apt-get update
sudo apt-get install -y build-essential clang pkg-config libgit2-dev libcurl4-openssl-dev zstd
rustup toolchain install 1.100.0 --profile minimal
make USE_LIBTCC=1 zovc
mkdir -p "$TOOL_DIR/lean" "$TOOL_DIR/goose" "$TOOL_DIR/blood"

curl -fL --retry 3 https://github.com/leanprover/lean4/releases/download/v4.37.1/lean-4.37.1-linux.tar.zst -o "$TOOL_DIR/lean.tar.zst"
printf '%s  %s\n' 'dd354d8f12414de3ca9c53290c70c38f4272bd6d6c9b659da24fd3438873bea1' "$TOOL_DIR/lean.tar.zst" | sha256sum -c -
tar --zstd -xf "$TOOL_DIR/lean.tar.zst" -C "$TOOL_DIR/lean" --strip-components=1

curl -fL --retry 3 https://github.com/aardappel/goose/releases/download/v2026.6/goose-v2026.6-linux-x64.tar.gz -o "$TOOL_DIR/goose.tar.gz"
printf '%s  %s\n' '76a4b32b72f8af6e2dbe117a7bcb39318a95781c1f0292e27bc946a83702640b' "$TOOL_DIR/goose.tar.gz" | sha256sum -c -
tar -xzf "$TOOL_DIR/goose.tar.gz" -C "$TOOL_DIR/goose"
GOOSE_BIN="$(find "$TOOL_DIR/goose" -type f -name goose -print -quit)"
test -n "$GOOSE_BIN"

curl -fL --retry 3 https://github.com/anomalyco/blood/releases/download/v0.0.24/blood-0.0.24-linux-x86_64.tar.gz -o "$TOOL_DIR/blood.tar.gz"
printf '%s  %s\n' 'e17a873659d8efbc8b772a50fdfda5d4caa34918f03d69b7bbc519028aceda94' "$TOOL_DIR/blood.tar.gz" | sha256sum -c -
tar -xzf "$TOOL_DIR/blood.tar.gz" -C "$TOOL_DIR/blood"
BLOOD_BIN="$(find "$TOOL_DIR/blood" -maxdepth 4 -type f -name blood -print -quit)"
test -n "$BLOOD_BIN"
chmod +x "$BLOOD_BIN"

{
  echo '# Zov benchmark run'
  echo
  echo "Requested repetitions: $RUN_COUNT (odd). GitHub-hosted runner: $(uname -srvmo)."
  awk -F: '/^Model name/ {gsub(/^[ \t]+/, "", $2); print "CPU: " $2; exit}' /proc/cpuinfo
  awk '/^MemTotal:/ {printf "Memory: %.1f GiB\n", $2/1024/1024; exit}' /proc/meminfo
  echo
  python3 bench/cross_language.py ./zov --cc "$(command -v clang)" --gcc "$(command -v gcc)" \
    --rustc "$(rustup which rustc --toolchain 1.100.0)" --lean "$TOOL_DIR/lean/bin/lean" \
    --leanc "$TOOL_DIR/lean/bin/leanc" --goose "$GOOSE_BIN" --blood "$BLOOD_BIN" \
    --blood-std-store "$(dirname "$BLOOD_BIN")/std-store" --runs "$RUN_COUNT"
  echo
  python3 bench/native_call.py ./zov --cc "$(command -v clang)" --runs "$RUN_COUNT"
} 2>&1 | tee "$REPORT"

if [ -n "${GITHUB_STEP_SUMMARY:-}" ]; then
  cat "$REPORT" >> "$GITHUB_STEP_SUMMARY"
fi
