#!/usr/bin/env bash
# Reproducible target build isolated from system ESP-IDF installations.
# Usage: build_wsl.sh [--clean-config] [--board waveshare-s3-lcd-147|tdongle-s3]
set -euo pipefail
clean_config=0
board=waveshare-s3-lcd-147
while [ $# -gt 0 ]; do
    case "$1" in
        --clean-config) clean_config=1 ;;
        --board) board="${2:-}"; shift ;;
        *) echo "Unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done
case "$board" in
    waveshare-s3-lcd-147) build_dir=build; sdkconfig=sdkconfig; defaults="sdkconfig.defaults"; out_name=firmware ;;
    tdongle-s3) build_dir=build-tdongle-s3; sdkconfig=build-tdongle-s3/sdkconfig
                defaults="sdkconfig.defaults;sdkconfig.defaults.tdongle_s3"; out_name=firmware-tdongle-s3 ;;
    *) echo "Unknown board: $board (waveshare-s3-lcd-147 or tdongle-s3)" >&2; exit 2 ;;
esac
repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cache_root="${VAULT_BUILD_CACHE:-/var/tmp/esp32-vault-toolchain}"
idf_root="$cache_root/esp-idf-v5.5.5"
export IDF_TOOLS_PATH="$cache_root/tools"
mkdir -p "$cache_root"
if [ ! -f "$idf_root/tools/idf.py" ]; then
    git clone --branch v5.5.5 --depth 1 --recursive --shallow-submodules https://github.com/espressif/esp-idf.git "$idf_root"
fi
if ! compgen -G "$IDF_TOOLS_PATH/python_env/idf5.5_py*_env/bin/python" > /dev/null; then
    "$idf_root/install.sh" esp32s3
fi
# ESP-IDF activation scripts may inspect unset shell variables.
set +u
. "$idf_root/export.sh"
set -u
project="$cache_root/project"
mkdir -p "$project"
tar -C "$repo_root" --exclude='./build' --exclude='./build-*' --exclude='./managed_components' --exclude='./.git' --exclude='./artifacts' --exclude='__pycache__' -cf - . | tar -C "$project" -xf -
cd "$project/firmware"
idf=(idf.py -B "$build_dir" -D SDKCONFIG="$sdkconfig" -D SDKCONFIG_DEFAULTS="$defaults")
if [ "$clean_config" = 1 ]; then rm -f "$sdkconfig"; fi
if [ ! -f "$sdkconfig" ]; then "${idf[@]}" set-target esp32s3; fi
"${idf[@]}" reconfigure > "$cache_root/configure.log" 2>&1 || { tail -60 "$cache_root/configure.log"; exit 1; }
if ! "${idf[@]}" build > "$cache_root/build.log" 2>&1; then tail -80 "$cache_root/build.log"; exit 1; fi
tail -18 "$cache_root/build.log"
out="$repo_root/artifacts/$out_name"
mkdir -p "$out/bootloader" "$out/partition_table"
cp dependencies.lock "$repo_root/firmware/dependencies.lock"
cp "$build_dir/esp32_vault.bin" "$build_dir/esp32_vault.elf" "$build_dir/flash_args" "$out/"
cp "$build_dir/bootloader/bootloader.bin" "$out/bootloader/"
cp "$build_dir/partition_table/partition-table.bin" "$out/partition_table/"
cp "$sdkconfig" "$out/sdkconfig.built"
echo "Build artifacts for $board copied to $out"
cp "$cache_root/build.log" "$out/build.log"
