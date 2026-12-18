#!/usr/bin/env bash
# Use the same partition layout and file checks for individual and batch images.
set -euo pipefail

case "${1:-}" in
    -h) echo "Usage: $0 -c  (merge each config-*.bin in the current directory)"; exit 0 ;;
    -c) ;;
    *) echo "Usage: $0 -c" >&2; exit 2 ;;
esac

shopt -s nullglob
configs=(config-*.bin)
if (( ${#configs[@]} == 0 )); then
    echo "No config-*.bin files found" >&2
    exit 1
fi

merge="$(dirname -- "${BASH_SOURCE[0]}")/merge_bin.sh"
for config in "${configs[@]}"; do
    ESP_MINER_CONFIG_BIN="$config" "$merge" -c "esp-miner-factory-${config#config-}"
done
