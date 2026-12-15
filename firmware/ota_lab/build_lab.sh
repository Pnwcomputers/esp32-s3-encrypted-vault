#!/usr/bin/env bash
# Host builds only. No flash, eFuse, or private-key upload commands.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
out="$(realpath -m "${1:?usage: bash build_lab.sh NEW_OUTPUT_DIRECTORY}")"
if [[ -e "$out" ]]; then echo "Output must not already exist" >&2; exit 1; fi
: "${IDF_PATH:?Activate ESP-IDF v5.5.5 first}"
idf.py --version | grep -E 'v5\.5\.5([[:space:]]|$)'
work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
umask 077
openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:3072 -out "$work/key.pem"
openssl pkey -in "$work/key.pem" -pubout -out "$work/public.pem"
openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:3072 -out "$work/wrong.pem"
openssl pkey -in "$work/wrong.pem" -pubout -out "$work/wrong-public.pem"
mkdir -p "$out"
build_one() {
    local board="$1" role="$2" project="$work/$1-$2"
    mkdir -p "$project/main"
    cp "$here/CMakeLists.txt" "$here/sdkconfig.defaults" "$project/"
    cp "$here/main/CMakeLists.txt" "$here/main/lab.c" "$project/main/"
    cp "$here/../partitions.production.proposed.csv" "$project/partitions.csv"
    printf '\nCONFIG_SECURE_BOOT_SIGNING_KEY="%s"\n' "$work/key.pem" >> "$project/sdkconfig.defaults"
    if [[ "$role" == runner ]]; then
        local other=waveshare
        [[ "$board" == waveshare ]] && other=tdongle
        cp "$work/$board-candidate/build/vault_lab_$board.bin" "$project/main/candidate.bin"
        cp "$work/$other-candidate/build/vault_lab_$other.bin" "$project/main/other_board.bin"
    fi
    (cd "$project" && idf.py -D IDF_TARGET=esp32s3 -D LAB_BOARD="$board" -D LAB_ROLE="$role" build)
    local cfg="$project/sdkconfig"
    for option in SECURE_BOOT SECURE_FLASH_ENC_ENABLED BOOTLOADER_APP_ANTI_ROLLBACK; do
        if grep -q "^CONFIG_${option}=y$" "$cfg"; then
            echo "Irreversible option enabled: $option" >&2; exit 1
        fi
    done
    for option in SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT SECURE_SIGNED_APPS_RSA_SCHEME BOOTLOADER_APP_ROLLBACK_ENABLE ESP_CONSOLE_USB_SERIAL_JTAG; do
        grep -q "^CONFIG_${option}=y$" "$cfg"
    done
    local bin="$project/build/vault_lab_$board.bin"
    espsecure.py verify_signature --version 2 --keyfile "$work/public.pem" "$bin"
    if espsecure.py verify_signature --version 2 --keyfile "$work/wrong-public.pem" "$bin"; then
        echo "Wrong-key verification unexpectedly passed" >&2; exit 1
    fi
    python - "$bin" "$work/tampered.bin" <<'PY'
import pathlib, sys
image = bytearray(pathlib.Path(sys.argv[1]).read_bytes())
image[-4096 + 32] ^= 1
pathlib.Path(sys.argv[2]).write_bytes(image)
PY
    if espsecure.py verify_signature --version 2 --keyfile "$work/public.pem" "$work/tampered.bin"; then
        echo "Tampered image unexpectedly verified" >&2; exit 1
    fi
    echo "Signature evidence: $board $role accepted correct key; rejected wrong key and tamper"
    local dest="$out/$board/$role"
    mkdir -p "$dest/bootloader" "$dest/partition_table"
    cp "$bin" "$project/build/flash_args" "$dest/"
    cp "$project/build/bootloader/bootloader.bin" "$dest/bootloader/"
    cp "$project/build/partition_table/partition-table.bin" "$dest/partition_table/"
    # Publish resolved options without leaking an ephemeral private-key path.
    sed '/^CONFIG_SECURE_BOOT_SIGNING_KEY=/d' "$cfg" > "$dest/sdkconfig.built"
    (cd "$dest" && sha256sum "vault_lab_$board.bin" bootloader/bootloader.bin partition_table/partition-table.bin flash_args sdkconfig.built > SHA256SUMS)
}
for board in waveshare tdongle; do build_one "$board" candidate; done
for board in waveshare tdongle; do build_one "$board" runner; done
cp "$work/public.pem" "$out/LAB_PUBLIC_KEY.pem"
echo "Lab binaries and signature evidence created. Private keys are disposable and removed on exit."
