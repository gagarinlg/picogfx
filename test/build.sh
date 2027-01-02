#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
# Builds the simulator and the test programs for both chips into build/. With VENDOR set to the directory that holds the
# vendor's packages (NemaGFX_...), the same tests are built with the vendor library as well.
# The vector graphics are always part of the tests.
# PGX_FLAGS are options for the library alone; with FIXED=1 it is compiled only for the chip it is tested with.
#   ARM_GCC   directory of arm-none-eabi-gcc     HOST_GCC   directory of a gcc for the PC (makes a DLL)
cd "$(dirname "$0")/.." || exit 1
mkdir -p build
PATH="$HOST_GCC:$PATH" gcc -std=c99 -O2 -Wall -Wextra -shared -o build/pgx_sim.dll sim/pgx_sim.c -lm || exit 1
TEST_FLAGS="-DTEST_VG $TEST_FLAGS"
FLAGS="-mthumb -mfloat-abi=hard -std=gnu11 -Os -ffunction-sections"
M7="-mcpu=cortex-m7 -mfpu=fpv5-d16"
M33="-mcpu=cortex-m33 -mfpu=fpv5-sp-d16"
LINK="-nostartfiles -Wl,-Ttext=0x08000000 -Wl,-Tdata=0x20000000 -Wl,-emain -lm --specs=nosys.specs"
own() {
    rm -rf "build/obj_$1" "build/own_$1.elf"; mkdir -p "build/obj_$1"
    for f in src/*.c; do
        "$ARM_GCC/arm-none-eabi-gcc" $2 $FLAGS $PGX_FLAGS ${FIXED:+-DPGX_GPU=$4} -Wall -Wextra -Wshadow -Wdouble-promotion -Iinclude -c "$f" -o "build/obj_$1/$(basename "$f" .c).o" || return 1
    done
    rm -rf "build/port_$1"; mkdir -p "build/port_$1"
    "$ARM_GCC/arm-none-eabi-gcc" $2 $FLAGS -Wall -Wextra "-DPGX_PORT_STM32$3" -Iinclude -Iport -c port/pgx_port_stm32.c -o "build/port_$1/port.o" || return 1
    "$ARM_GCC/arm-none-eabi-gcc" $2 $FLAGS -Wall $TEST_FLAGS -Icompat -Iinclude -Itest test/*.c "build/obj_$1"/*.o $LINK -o "build/own_$1.elf" 2>&1 | grep -E "error|warning: [^_]|undefined" | grep -v "not implemented"
    [ -f "build/own_$1.elf" ]
}
vendor() {
    rm -f "build/vendor_$1.elf"
    "$ARM_GCC/arm-none-eabi-gcc" $2 $FLAGS -w $TEST_FLAGS "-I$VENDOR/$3/include" -Itest test/*.c -Wl,--whole-archive "$VENDOR/$3/lib/core/$4/gcc/libnemagfx-float-abi-hard.a" -Wl,--no-whole-archive $LINK -o "build/vendor_$1.elf" 2>&1 | grep -E "error|undefined"
    [ -f "build/vendor_$1.elf" ]
}
jobs=""
own h7s7 "$M7" H7S7 PGX_GPU_H7RS & jobs="$jobs $!"
own u5g9 "$M33" U5G9 PGX_GPU_U5G & jobs="$jobs $!"
if [ -n "$VENDOR" ]; then
    vendor h7s7 "$M7" NemaGFX_NemaP_m7_r01 cortex_m7 & jobs="$jobs $!"
    vendor u5g9 "$M33" NemaGFX_NemaPVG_m33_r01 cortex_m33 & jobs="$jobs $!"
fi
result=0
for job in $jobs; do
    wait "$job" || result=1
done
ls build/*.elf
[ $result = 0 ] || echo "The build failed." >&2
exit $result
