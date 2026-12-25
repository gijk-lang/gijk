#!/usr/bin/env bash
# Everything that docs/case-study-1.md measures. Needs git, make, python3, clang and gijk.
#
#   ./run.sh build            get darkhttpd, and build it with its own parser and with the Gijk one
#   ./run.sh tests            the tests of darkhttpd, for both (not as root)
#   ./run.sh compare          both parsers on a million random requests, in one program
#   ./run.sh fuzz [s] [seed]  libFuzzer looks for a request that they read differently , for s seconds (86400 is a day)
#   ./run.sh speed            nanoseconds for one request
#   ./run.sh size             bytes and lines of code
#
# GIJK, CC and WORK change the compiler, the C compiler and the folder for the results.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
gijk=${GIJK:-gijk}
cc=${CC:-clang}
work=${WORK:-$here/work}
commit=71dd1e983d6b18b0d4cd6f80d07b7bb1e24c5df1
c_flags=(-std=gnu2x -w -I"$work/lib" -I"$here")
checked=(-g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all)

# A test run that stopped leaves folders that cannot be read.
tidy() {
    for left in "$work"/*/devel/tmp.httpd.tests; do
        [ ! -d "$left" ] || { chmod -R u+rwx "$left" && rm -rf "$left"; }
    done
}

build() {
    mkdir -p "$work"
    if [ ! -d "$work/c" ]; then
        git clone -q https://github.com/emikulic/darkhttpd "$work/c"
        git -C "$work/c" checkout -q "$commit"
    fi
    tidy
    rm -rf "$work/gijk"
    cp -r "$work/c" "$work/gijk"
    mkdir -p "$work/lib"
    "$gijk" build --lib -o "$work/lib/request" "$here/request.gijk"
    python3 "$here/use_gijk.py" "$work/c/darkhttpd.c" "$work/gijk/darkhttpd.c"
    "$cc" -O2 -w "$work/c/darkhttpd.c" -o "$work/darkhttpd-c"
    "$cc" -O2 "${c_flags[@]}" "$work/gijk/darkhttpd.c" "$work/lib/request.c" -o "$work/darkhttpd-gijk"
    echo "made $work/darkhttpd-c and $work/darkhttpd-gijk"
}

need_build() { [ -x "$work/darkhttpd-gijk" ] || build; }

# The tests are not changed. They build darkhttpd.c, and the Gijk part comes in as one more object file.
own_tests() {
    local flags="-g -O2 -fsanitize=address -fsanitize=undefined -w"
    "$cc" $flags -std=gnu2x -c "$work/lib/request.c" -o "$work/request.o"
    tidy
    for kind in c gijk; do
        local extra="" log="$work/tests-$kind.txt"
        [ $kind = gijk ] && extra="-Wno-unused-command-line-argument -I$work/lib -I$here $work/request.o"
        make -C "$work/$kind/devel" clean >/dev/null
        if make -C "$work/$kind/devel" CC="$cc" CCFLAGS="$flags $extra" >"$log" 2>&1; then
            echo "$kind: passed, $(grep -c '^===> \(run\|test\)' "$log") groups with $(grep -o '^Ran [0-9]* test' "$log" | awk '{n += $2} END {print n + 0}') tests over the network"
        else
            tail -20 "$log"
            echo "$kind: FAILED, see $log"
            return 1
        fi
    done
}

compare() {
    "$cc" "${checked[@]}" "${c_flags[@]}" -I"$work/c" "$here/compare.c" "$work/lib/request.c" -o "$work/compare"
    "$work/compare"
}

fuzz() { # seconds, seed
    clang "${checked[@]}" -fsanitize=fuzzer -DFUZZ "${c_flags[@]}" -I"$work/c" "$here/compare.c" "$work/lib/request.c" -o "$work/fuzz"
    mkdir -p "$work/corpus"
    (cd "$work" && ./fuzz -max_total_time="${1:-60}" -seed="${2:-0}" -max_len=2000 -timeout=5 -rss_limit_mb=4096 -dict="$here/fuzz.dict" -print_final_stats=1 corpus >fuzz.txt 2>&1) || {
        grep -A1 -m1 "^different" "$work/fuzz.txt" || tail -20 "$work/fuzz.txt"
        echo "the fuzzer found something, see $work/fuzz.txt"
        return 1
    }
    grep "^Done" "$work/fuzz.txt"
}

speed() {
    "$cc" -O2 "${c_flags[@]}" -I"$work/c" "$here/compare.c" "$work/lib/request.c" -o "$work/speed"
    "$work/speed" speed
}

size() {
    for kind in c gijk; do
        cp "$work/darkhttpd-$kind" "$work/small"
        strip "$work/small"
        echo "darkhttpd-$kind: $(wc -c <"$work/small") bytes after strip"
    done
    echo "lines of code without comments and empty lines:"
    python3 "$here/use_gijk.py" "$work/c/darkhttpd.c" /dev/null
    python3 "$here/use_gijk.py" lines "$here/request.gijk" "$here/glue.h"
}

case "${1:-}" in
    build) build ;;
    tests) need_build; own_tests ;;
    compare) need_build; compare ;;
    fuzz) need_build; fuzz "${2:-60}" "${3:-0}" ;;
    speed) need_build; speed ;;
    size) need_build; size ;;
    *) sed -n '2,12s/^# \{0,1\}//p' "$0"; exit 2 ;;
esac
