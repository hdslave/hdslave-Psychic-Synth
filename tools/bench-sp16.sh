#!/bin/sh
# Guest instructions per audio callback of the unit build under qemu-arm as a Cortex-A9: 44.1 kHz, 64-frame blocks,
# 120 BPM, for each bench mode (tests/bench-sp16.cpp). Runs in sp16-toolchain:gcc11-egl through the melodee VM; the
# QEMU 7.x plug-in header (qemu-plugin.h, QEMU_PLUGIN_VERSION 1) must be in build/.
#   tools/bench-sp16.sh [SECONDS]          after make sp16 (build/Psychic-sp16.clap)
# A 64-frame block at 44.1 kHz lasts 1,451 us. These are instruction counts, not cycles: the unit's cache misses,
# stalls and its other work are not in them.
set -eu
cd "$(dirname "$0")/.."
CONTEXT=${DOCKER_CONTEXT:-colima-melodee}
SECONDS_RUN=${1:-4}
[ -f build/qemu-plugin.h ] || { echo "build/qemu-plugin.h is missing (the QEMU 7.x plug-in API header)" >&2; exit 2; }
[ -f build/Psychic-sp16.clap ] || { echo "build/Psychic-sp16.clap is missing: run make sp16 first" >&2; exit 2; }
docker --context "$CONTEXT" run --rm --platform linux/arm64 -v "$PWD:/work" -w /work sp16-toolchain:gcc11-egl sh -eu -c "
    work=\$(mktemp -d build/sp16-bench.XXXXXX)
    trap 'rm -rf \"\$work\"' EXIT
    cc -O2 -Wall -Wextra -Werror -fPIC -shared -Ibuild tools/qemu-callback-count.c -o \$work/count.so
    arm-linux-gnueabi-g++ -std=c++17 -O2 -Wall -Wextra -Werror -Wno-psabi -march=armv7-a -no-pie -Ithird_party/clap/include \
        tests/bench-sp16.cpp -static-libgcc -static-libstdc++ -ldl -o \$work/bench
    markers=\$(arm-linux-gnueabi-nm \$work/bench | awk '\$3==\"bench_begin\" {b=\$1} \$3==\"bench_end\" {e=\$1} END {if (!b || !e) exit 1; print \"begin=\" b \",end=\" e}')
    cp build/Psychic-sp16.clap \$work/Psychic.clap
    sha256sum \$work/Psychic.clap | sed 's| .*|  build/Psychic-sp16.clap|'
    for mode in worst typical turning stopped; do
        report=\$(cd \$work && qemu-arm -cpu cortex-a9 -L /opt/sp16/sysroot -plugin ./count.so,\$markers ./bench ./Psychic.clap \$mode $SECONDS_RUN 2>&1)
        line=\$(printf '%s\n' \"\$report\" | grep '^Guest instructions per process call' || true)
        [ -n \"\$line\" ] || { printf '%s\n' \"\$report\" >&2; exit 1; }
        printf '%-8s %s\n' \$mode \"\${line#Guest instructions per process call: }\"
    done"
