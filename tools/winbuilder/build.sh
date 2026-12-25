#!/bin/sh
# Builds the Windows generator of neoturfmasters.z64 (developer machine, Go 1.24+).
#   tools/winbuilder/build.sh ROM.z64 turfmast.zip neogeo.zip OUT.exe
# payload.bin (encrypted cartridge, ROM-derived) and the .exe stay out of git.
set -e
cd "$(dirname "$0")"
[ $# -eq 4 ] || { echo "uso: $0 ROM.z64 turfmast.zip neogeo.zip OUT.exe" >&2; exit 2; }
ROM=$(realpath "$1"); K=$(realpath "$2"); N=$(realpath "$3"); OUT=$(realpath -m "$4")
[ -f payload.bin ] || : > payload.bin	# go:embed needs the file to build the packer
go run . -pack "$ROM" payload.bin "$K" "$N"
GOOS=windows GOARCH=amd64 CGO_ENABLED=0 go build -trimpath -ldflags "-s -w" -o "$OUT" .
echo "listo: $OUT ($(wc -c < "$OUT") bytes)"
