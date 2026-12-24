#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause

set -eu
cd "$(dirname "$0")/../.."
filcc=${FILCC:-filcc}
if ! command -v "$filcc" >/dev/null; then
	echo "Fil-C compiler not found; set FILCC to its absolute path." >&2
	exit 1
fi
obj=$(mktemp -d "${TMPDIR:-/tmp}/kwx-filc-tests.XXXXXX")
trap 'rm -rf "$obj"' EXIT
trap 'exit 1' HUP INT TERM

build()
{
	"$filcc" -std=gnu11 -O2 -g -Wall -Wextra \
	    -Itests/filc/include -include tests/filc/compat.h -I. "$@"
}

wifi=drivers/bcht/wifi
build -I"$wifi" tests/bcht/test_tables.c "$wifi/bcht_tables.c" -o "$obj/test_tables"
"$obj/test_tables"
for test in test_rxd test_txd; do
	build "tests/mthm/$test.c" -o "$obj/$test"
	"$obj/$test"
done
build tests/mthm/test_bt.c drivers/mthm/bt/mthm_bt.c -o "$obj/test_bt"
"$obj/test_bt" firmware/mediatek/mt7925/BT_RAM_CODE_MT7925_1_1_hdr.bin
