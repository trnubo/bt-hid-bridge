#!/usr/bin/env bash
# Local CI: everything SPEC §8.1 requires, in one command.
#   scripts/ci.sh            full run (fuzz 30 s)
#   FUZZ_SECONDS=300 scripts/ci.sh
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
fuzz_seconds=${FUZZ_SECONDS:-30}
venv=${VENV:-$root/.venv}

step() { printf '\n=== %s\n' "$*"; }

step "venv (bridgectl, hid-tools, pytest)"
if [[ ! -x $venv/bin/python ]]; then
    python3 -m venv "$venv"
fi
"$venv/bin/pip" install -q -e "tools/bridgectl[test]" hid-tools

for type in Release Debug; do
    step "firmware $type"
    dir=firmware/build-ci-${type,,}
    cmake -S firmware -B "$dir" -G Ninja -DCMAKE_BUILD_TYPE=$type > /dev/null
    ninja -C "$dir" | grep -A1 -E '^\s+text' || true
done

for cc in gcc clang; do
    step "host tests ($cc, ASan + UBSan, descriptor check)"
    dir=tests/build-ci-$cc
    CC=$cc cmake -S tests -B "$dir" -G Ninja -DBRIDGE_SANITIZE=ON > /dev/null
    ninja -C "$dir" > /dev/null
    ctest --test-dir "$dir" --output-on-failure
done

step "fuzz (${fuzz_seconds}s per harness)"
CC=clang cmake -S fuzz -B fuzz/build -G Ninja > /dev/null
ninja -C fuzz/build > /dev/null
mkdir -p fuzz/corpus/fuzz_config fuzz/corpus/fuzz_bt fuzz/corpus/fuzz_hid
"$venv/bin/python" -I fuzz/seed_hid.py fuzz/corpus/fuzz_hid
"$venv/bin/python" -I fuzz/seed_corpus.py protocol/test_vectors.json fuzz/corpus/fuzz_config
for h in fuzz_config fuzz_bt fuzz_hid; do
    printf '%-12s ' "$h"
    fuzz/build/$h -max_total_time="$fuzz_seconds" -max_len=600 fuzz/corpus/$h 2>&1 | tail -1
done

step "bridgectl tests"
"$venv/bin/python" -m pytest -q tools/bridgectl/tests

step "web page codec (headless Chromium, shared vectors)"
browser=$(command -v chromium-browser || command -v chromium || command -v google-chrome || true)
if [[ -n $browser ]]; then
    result=$(timeout 120 "$browser" --headless=new --no-sandbox --disable-gpu \
        --allow-file-access-from-files --virtual-time-budget=10000 \
        --dump-dom "file://$root/web/tests/test.html" 2>/dev/null |
        sed -n 's/.*<pre id="result">\([^<]*\).*/\1/p')
    echo "${result:-no result}"
    [[ $result == PASS* ]] || { echo "web codec tests failed (open web/tests/test.html)"; exit 1; }
else
    echo "no Chromium found: web codec tests skipped"
fi

step "cppcheck"
cppcheck --quiet --enable=warning,style,performance,portability --std=c11 \
    --error-exitcode=1 --inline-suppr --suppress=missingIncludeSystem \
    -I firmware/src firmware/src/core firmware/src/usb/hid_report_desc.c tests/*.c fuzz/*.c

step "all checks passed"
