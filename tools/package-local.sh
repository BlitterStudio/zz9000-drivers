#!/bin/sh
set -eu

tag=${1:-local}
script_dir=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
repo_root=$(CDPATH='' cd -- "$script_dir/.." && pwd)
staging="$repo_root/zz9000-drivers-$tag"
archive="$repo_root/zz9000-drivers-$tag.lha"
inst="$repo_root/installer/ZZ9000Installer"

# Python interpreter: python3 on CI/Linux; Windows may expose a Store
# alias stub that prints an install hint instead of running, so verify
# it actually executes and fall back to python.
if python3 -c "pass" >/dev/null 2>&1; then
    PY=python3
else
    PY=python
fi

cd "$repo_root"
tools/check-release.sh

# Amiga-side manuals ship as AmiGuide databases generated from the
# canonical Markdown sources (raw .md has no Amiga reader). Locate the
# SDK subtree exactly like sdk/build.sh: explicit ZZ9000_SDK (pointing
# at the sdk/ subtree root), a sibling firmware checkout's sdk/, or the
# sdk/work/zz9000-firmware clone.
if [ -n "${ZZ9000_SDK:-}" ]; then
    sdk_src=$ZZ9000_SDK
elif [ -f "$repo_root/../zz9000-firmware/sdk/scripts/md2guide.py" ]; then
    sdk_src="$repo_root/../zz9000-firmware/sdk"
elif [ -f "$repo_root/sdk/work/zz9000-firmware/sdk/scripts/md2guide.py" ]; then
    sdk_src="$repo_root/sdk/work/zz9000-firmware/sdk"
else
    echo "ERROR: no SDK tree for md2guide; set ZZ9000_SDK=/path/to/sdk or run sdk/build.sh first" >&2
    exit 1
fi
md2guide=$sdk_src/scripts/md2guide.py
SIBLINGS="--sibling ahi.guide --sibling usb-poseidon.guide --sibling ZZCapture.guide --sibling aar-run.guide --sibling sdk.guide --sibling amissl.guide --sibling ZZPlay.guide --sibling ZZTop.guide --sibling tools.guide"
make_guide() {
    # shellcheck disable=SC2086
    "$PY" "$md2guide" --name "$2" $SIBLINGS "$repo_root/$1" "$inst/Docs/$2.guide"
}

rm -rf "$staging" "$archive"

install -Dm644 rtg/ZZ9000.card                  "$inst/Libs/Picasso96/ZZ9000.card"
install -Dm644 mhi/mhizz9000.library            "$inst/Libs/MHI/mhizz9000.library"
install -Dm644 usb-poseidon/zzusbhw.device      "$inst/Devs/USBHardware/zzusbhw.device"
install -Dm644 net/ZZ9000Net.device             "$inst/Devs/Networks/ZZ9000Net.device"
install -Dm644 ahi/driver/zz9000ax.audio        "$inst/Devs/AHI/zz9000ax.audio"
install -Dm644 ahi/driver/ZZ9000AX              "$inst/Devs/AudioModes/ZZ9000AX"
install -Dm755 ZZTop/ZZTop                      "$inst/Tools/ZZTop"
install -Dm755 ZZScanlines/ZZScanlines          "$inst/Tools/ZZScanlines"
install -Dm755 ZZGamma/ZZGamma                "$inst/Tools/ZZGamma"
install -Dm755 ZZFwUpdate/ZZFwUpdate            "$inst/Tools/ZZFwUpdate"
install -Dm755 net/ZZNetStats/ZZNetStats        "$inst/Tools/ZZNetStats"
install -Dm755 ZZDiag/ZZDiag                    "$inst/Tools/ZZDiag"
install -Dm755 ZZNetReady/ZZNetReady              "$inst/Tools/ZZNetReady"
install -Dm755 ZZCapture/ZZCapture              "$inst/Tools/ZZCapture"
# Run by the installer from its own drawer; never installed on the Amiga.
install -Dm755 rtg/ZZMigrateIcon                "$inst/Tools/ZZMigrateIcon"
make_guide ahi/README.md ahi
make_guide usb-poseidon/README.md usb-poseidon
make_guide ZZCapture/README.md ZZCapture
make_guide ZZTop/README.md ZZTop
make_guide docs/cli-tools.md tools
# Diagnostic-only MHI build (feeder-vs-pump hardware isolation); staged
# under Docs, deliberately never installed as the production library.
if [ -f mhi/mhizz9000.library.decode-only ]; then
    install -Dm644 mhi/mhizz9000.library.decode-only \
        "$inst/Docs/mhizz9000.library.decode-only"
fi

# SDK runtime payloads (built by sdk/build.sh from the firmware SDK;
# sdk/SDK_REF pins the firmware commit when that script clones it).
install -Dm644 sdk/out/Libs/zz9k.library        "$inst/Libs/zz9k.library"
install -Dm644 sdk/out/Libs/aar.library         "$inst/Libs/aar.library"
install -Dm644 sdk/out/Libs/mpega.library       "$inst/Libs/mpega.library"
install -Dm644 sdk/out/Classes/DataTypes/zz9k-picture.datatype \
                                                "$inst/Classes/DataTypes/zz9k-picture.datatype"
install -Dm644 sdk/out/Classes/DataTypes/zz9k-sound.datatype \
                                                "$inst/Classes/DataTypes/zz9k-sound.datatype"
mkdir -p "$inst/Storage/DataTypes"
cp -R sdk/out/Storage/DataTypes/.               "$inst/Storage/DataTypes/"
# End-user CLI tools collected by sdk/build.sh (diagnostics + feature tools).
# Drop the old viewer command an earlier packaging run may have staged; the
# installer's zz9k-#? pattern would still put it in C:.
rm -f "$inst/Tools/zz9k-view"
for tool in zz9k-info zz9k-services zz9k-mp3 zz9k-cryptobench zz9k-archive zz9k-blockstore; do
    install -Dm755 "sdk/out/C/$tool" "$inst/Tools/$tool"
done
# ZZPlay and ZZView ship with their icons; the installer puts them in the
# ZZ9000 drawer.
install -Dm755 sdk/out/C/ZZPlay      "$inst/Tools/ZZPlay"
install -Dm644 sdk/out/C/ZZPlay.info "$inst/Tools/ZZPlay.info"
install -Dm755 sdk/out/C/ZZView      "$inst/Tools/ZZView"
install -Dm644 sdk/out/C/ZZView.info "$inst/Tools/ZZView.info"
make_guide sdk/README.md sdk
# ZZPlay ships an end-user manual; the manual also tells people to copy
# the project icon out of Docs/.
install -Dm644 sdk/out/Docs/ZZPlay.guide        "$inst/Docs/ZZPlay.guide"
install -Dm644 sdk/out/Docs/ZZPlay-project.info "$inst/Docs/ZZPlay-project.info"
# zz9k-blockstore's manual, built by the SDK from sdk/docs/zz9k-blockstore.md.
install -Dm644 sdk/out/Docs/zz9k-blockstore.guide "$inst/Docs/zz9k-blockstore.guide"
# aar-run comes from the SDK package too: the launcher is built in the aar
# repository. It ships with its icon and its manual (already an AmiGuide
# database), and the installer puts the command in C:.
install -Dm755 sdk/out/C/aar-run                "$inst/Tools/aar-run"
install -Dm644 sdk/out/C/aar-run.info           "$inst/Tools/aar-run.info"
install -Dm644 sdk/out/Docs/aar-run.guide       "$inst/Docs/aar-run.guide"

# Accelerated AmiSSL core libraries, per CPU (optional: built by
# amissl/build.sh, slow). amissl_v362 serves AmiSSL 5 applications,
# amissl_v41x AmiSSL 6 ones. Laid out exactly like AmiSSL's own release,
# Libs/AmiSSL/<cpu>/, so the installer can pick the build matching the host
# CPU (68020-40 covers 68020/030/040(/080); 68060 its own). An os3-68020 lib
# on a 68060 traps and emulates 64-bit multiplies in software (~2.5x slower
# crypto), so this match matters.
staged_amissl=0
# Drop any stale flat-layout copy from an earlier packaging run.
rm -f "$inst/Libs/AmiSSL/amissl_v362.library"
for cpu in 68020-40 68060; do
    for lib in amissl_v362.library amissl_v41x.library; do
        if [ -f "amissl/out/$cpu/$lib" ]; then
            install -Dm644 "amissl/out/$cpu/$lib" "$inst/Libs/AmiSSL/$cpu/$lib"
            staged_amissl=1
        fi
    done
done
if [ "$staged_amissl" = 1 ]; then
    make_guide amissl/README.md amissl
else
    echo "NOTE: amissl/out/<cpu>/amissl_v*.library not built; packaging without it" >&2
fi

mkdir -p "$staging"
"$PY" "$md2guide" --name ZZ9000Installer installer/README.md "$inst/Docs/ZZ9000Installer.guide"
cp "$inst/Docs/ZZ9000Installer.guide" "$staging/ZZ9000Installer.guide"
cp "$inst/Docs/ZZ9000Installer.guide.info" "$staging/ZZ9000Installer.guide.info"
cp installer/ZZ9000Installer.info "$staging/ZZ9000Installer.info"
cp -R installer/ZZ9000Installer "$staging/ZZ9000Installer"
# The unpacked release drawer gets the installer drawer's icon.
cp installer/ZZ9000Installer.info "$staging.info"
# .keep files only exist to keep empty source dirs in git.
find "$staging" -name '.keep' -type f -delete
"$PY" tools/encode-amiga-docs.py "$staging"
sh tools/create-lha.sh "$archive" "$(basename "$staging")" "$(basename "$staging").info"
printf '%s\n' "$archive"
