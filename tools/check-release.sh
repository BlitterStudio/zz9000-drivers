#!/bin/sh
set -eu

quick=0
if [ "${1:-}" = "--quick" ]; then
    quick=1
fi

missing=0
check_file() {
    if [ ! -f "$1" ]; then
        echo "MISSING: $1" >&2
        missing=1
    fi
}

check_exec() {
    check_file "$1"
    # MSYS/DrvFs mounts cannot store the POSIX exec bit for cross-built
    # binaries (chmod is a no-op without metadata); presence and a
    # non-empty file stand in for executability there. CI runs on Linux.
    case "$(uname -s)" in
        MINGW*|MSYS*|CYGWIN*) [ -f "$1" ] && [ -s "$1" ] && return 0 ;;
    esac
    if [ -f "$1" ] && [ ! -x "$1" ]; then
        echo "NOT EXECUTABLE: $1" >&2
        missing=1
    fi
}

check_file README.md
check_file installer/README.md
check_file installer/ZZ9000Installer/Install\ ZZ9000
check_file installer/ZZ9000Installer/Devs/Picasso96Settings
check_file installer/ZZ9000Installer/Devs/Picasso96Settings-Z3
check_file installer/ZZ9000Installer/Devs/NetInterfaces/ZZ9000Net
check_file ahi/README.md
check_file usb-poseidon/README.md
check_file docs/usb-qualification-matrix.md
check_file ZZCapture/README.md
check_file sdk/README.md
check_file sdk/SDK_REF
check_file amissl/README.md

case "${GITHUB_REF:-}" in
    refs/tags/v*-rc*)
        tag=${GITHUB_REF#refs/tags/}
        build=$(cut -c1-12 sdk/SDK_REF)
        if ! grep -Fq "\"$build\", \"$tag\"" common/fw_identity.h; then
            echo "ZZTop: add firmware build $build for $tag to common/fw_identity.h" >&2
            exit 1
        fi
        ;;
esac

if [ "$quick" -eq 0 ]; then
    check_file rtg/ZZ9000.card
    check_file usb-poseidon/zzusbhw.device
    check_file net/ZZ9000Net.device
    check_file ahi/driver/zz9000ax.audio
    check_file ahi/driver/ZZ9000AX
    check_file mhi/mhizz9000.library
    check_file sd-boot/zzsd.device
    check_exec ZZTop/ZZTop
    check_exec ZZScanlines/ZZScanlines
    check_exec ZZGamma/ZZGamma
    check_exec ZZFwUpdate/ZZFwUpdate
    check_exec net/ZZNetStats/ZZNetStats
    check_exec ZZDiag/ZZDiag
    check_exec ZZNetReady/ZZNetReady
    check_exec ZZCapture/ZZCapture
    check_exec rtg/ZZMigrateIcon

    # SDK runtime payloads (sdk/build.sh).
    check_file sdk/out/Libs/zz9k.library
    check_file sdk/out/Libs/aar.library
    check_file sdk/out/Libs/mpega.library
    check_file sdk/out/Classes/DataTypes/zz9k-picture.datatype
    check_file sdk/out/Classes/DataTypes/zz9k-sound.datatype
    check_file sdk/out/C/zz9k-info
    check_file sdk/out/C/zz9k-services
    check_file sdk/out/C/ZZPlay
    check_file sdk/out/C/ZZPlay.info
    check_file sdk/out/C/ZZView
    check_file sdk/out/C/ZZView.info
    # ZZPlay's manual and project icon reached RC-1 only on GitHub: the
    # release job copied sdk/README.md and nothing else out of the payload.
    check_file sdk/out/Docs/ZZPlay.guide
    check_file sdk/out/Docs/ZZPlay-project.info
    # aar-run is built and packaged by the firmware SDK: a Shell command with
    # its Workbench icon and manual, installed by the installer.
    check_file sdk/out/C/aar-run
    check_file sdk/out/C/aar-run.info
    check_file sdk/out/Docs/aar-run.guide
    check_file sdk/out/C/zz9k-mp3
    check_file sdk/out/C/zz9k-cryptobench
    check_file sdk/out/C/zz9k-archive
    # zz9k-blockstore manages the AAR block stores on the card; its manual
    # comes ready-made from the SDK package.
    check_file sdk/out/C/zz9k-blockstore
    check_file sdk/out/Docs/zz9k-blockstore.guide

    # The accelerated AmiSSL libraries (amissl/build.sh) are optional for
    # local packaging; release CI builds amissl_v362 and amissl_v41x for both
    # CPU variants (Libs/AmiSSL/<cpu>/). Warn without failing if any is missing.
    for cpu in 68020-40 68060; do
        for lib in amissl_v362.library amissl_v41x.library; do
            if [ ! -f "amissl/out/$cpu/$lib" ]; then
                echo "NOTE: amissl/out/$cpu/$lib not built (amissl/build.sh)" >&2
            fi
        done
    done

    if [ -f sd-boot/zzsd.device ]; then
        size=$(wc -c < sd-boot/zzsd.device | tr -d ' ')
        if [ "$size" -ge 7424 ]; then
            echo "TOO LARGE: sd-boot/zzsd.device is $size bytes, ceiling is 7423" >&2
            missing=1
        fi
    fi
fi

tracked_artifacts=$(
    for path in \
        rtg/ZZ9000.card \
        rtg/ZZMigrateIcon \
        usb-poseidon/zzusbhw.device \
        net/ZZ9000Net.device \
        net/ZZ9000Net.device.68000 \
        ahi/driver/zz9000ax.audio \
        ahi/driver/ZZ9000AX \
        mhi/mhizz9000.library \
        mhi/mhizz9000.library.debug \
        mhi/mhizz9000.library.trace \
        mhi/mhizz9000.library.trace.debug \
        sd-boot/zzsd.device \
        sd-boot/boot-rom/boot.bin \
        ZZFwUpdate/ZZFwUpdate \
        ZZScanlines/ZZScanlines \
        ZZGamma/ZZGamma \
        ZZTop/ZZTop \
        net/ZZNetStats/ZZNetStats \
        ZZDiag/ZZDiag \
        ZZCapture/ZZCapture \
        ahi/axtest/axtest \
        ahi/duplextest/ZZAXDuplexTest \
        ahi/voicetest/ZZAXVoiceTest
    do
        if git ls-files --error-unmatch "$path" >/dev/null 2>&1; then
            echo "$path"
        fi
    done
)
if [ -n "$tracked_artifacts" ]; then
    echo "Generated binaries are tracked; remove them with git rm --cached:" >&2
    echo "$tracked_artifacts" >&2
    missing=1
fi

exit "$missing"
