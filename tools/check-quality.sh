#!/bin/sh
set -eu

script_dir=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
repo_root=$(CDPATH='' cd -- "$script_dir/.." && pwd)
status=0

cd "$repo_root"

make -C rtg/tests test
python3 -m unittest tools/tests/test_repo_tooling.py

if command -v shellcheck >/dev/null 2>&1; then
    shellcheck \
        tools/amiga-docker.sh tools/build-all.sh tools/package-local.sh \
        tools/check-release.sh tools/check-quality.sh tools/stage-zz9k-headers.sh \
        tools/ahi-voice-tests.sh tools/ahi-lifecycle-test.sh \
        rtg/build.sh net/build.sh usb-poseidon/build.sh sd-boot/build.sh \
        ZZTop/build-gcc.sh \
        ahi/driver/build.sh ahi/axtest/build-gcc-single.sh \
        ahi/duplextest/build.sh ahi/voicetest/build.sh mhi/build.sh \
        ZZDiag/build.sh ZZCapture/build.sh \
        whdload-audio/build.sh whdload-audio/tests/run-tests.sh || status=$?
else
    echo "SKIP: shellcheck not installed"
fi

if command -v actionlint >/dev/null 2>&1; then
    actionlint .github/workflows/ci.yml || status=$?
else
    echo "SKIP: actionlint not installed"
fi

# ZZ9000.CFG keys must agree across both repos - see check-cfg-keys.sh. Needs
# a firmware checkout, so it is skipped when there is not one; CI always has
# one and runs it there.
if [ -r "${ZZ9K_FIRMWARE_DIR:-../zz9000-firmware}/ZZ9000.CFG" ]; then
    tools/check-cfg-keys.sh || status=$?
else
    echo "SKIP: no firmware checkout (ZZ9000.CFG key check)"
fi

# The SDK supplies the shared GlowIcon writer. Without a firmware checkout
# we can still check that the installer carries the same icon.
if [ -r "${ZZ9K_FIRMWARE_DIR:-../zz9000-firmware}/sdk/scripts/glowicon.py" ]; then
    python3 -B tools/make-zztop-icon.py --check || status=$?
else
    cmp ZZTop/ZZTop.info installer/ZZ9000Installer/Tools/ZZTop.info || status=$?
    echo "SKIP: no SDK GlowIcon writer (ZZTop artwork check)"
fi

if command -v cppcheck >/dev/null 2>&1; then
    cppcheck --enable=warning,style,performance,portability \
        --error-exitcode=1 --suppress=missingIncludeSystem \
        -Iinclude -Irtg rtg/tests/register_cache_test.c ZZDiag/ZZDiag.c || status=$?
else
    echo "SKIP: cppcheck not installed"
fi

exit "$status"
