#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../../../code"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
tests=../report/资料/challenge1
out=../report/evidence/challenge1
mkdir -p "$out"
gcc -O1 -g -fno-builtin -nostdinc -Wall -Werror -Wno-unused -D__riscv_xlen=64 \
    -fsanitize=address,undefined -fno-sanitize-recover=all -no-pie \
    -Ilibs -Ikern/{debug,driver,trap,mm,libs,sync,process,schedule,syscall} \
    "$tests/compare.c" kern/schedule/{basic_sched,default_sched,default_sched_stride}.c -o "$work/compare"
"$work/compare" | tee "$work/results.csv"
cp "$work/results.csv" "$out/results.csv"
python3 "$tests/qemu.py"
