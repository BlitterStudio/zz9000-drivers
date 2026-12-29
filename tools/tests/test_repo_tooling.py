import os
import pathlib
import re
import struct
import shutil
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[2]
GENERATED_ARTIFACT_PATHS = (
    "rtg/ZZ9000.card",
    "usb-poseidon/zzusbhw.device",
    "net/ZZ9000Net.device",
    "net/ZZ9000Net.device.68000",
    "ahi/driver/zz9000ax.audio",
    "ahi/driver/ZZ9000AX",
    "mhi/mhizz9000.library",
    "mhi/mhizz9000.library.debug",
    "mhi/mhizz9000.library.trace",
    "mhi/mhizz9000.library.trace.debug",
    "sd-boot/zzsd.device",
    "sd-boot/boot-rom/boot.bin",
    "ZZFwUpdate/ZZFwUpdate",
    "ZZScanlines/ZZScanlines",
    "ZZGamma/ZZGamma",
    "ZZTop/ZZTop",
    "net/ZZNetStats/ZZNetStats",
    "ZZDiag/ZZDiag",
    "ZZCapture/ZZCapture",
    "rtg/ZZMigrateIcon",
    "ahi/axtest/axtest",
    "ahi/duplextest/ZZAXDuplexTest",
    "ahi/voicetest/ZZAXVoiceTest",
)


def _be32(data, offset):
    return int.from_bytes(data[offset:offset + 4], "big")


def _skip_counted_string(data, offset):
    if offset + 4 > len(data):
        raise ValueError("truncated string length at %d" % offset)
    length = _be32(data, offset)
    end = offset + 4 + length
    if length == 0 or end > len(data) or data[end - 1] != 0:
        raise ValueError("bad counted string at %d length %d" % (offset, length))
    return end


def _skip_image(data, offset):
    if offset + 20 > len(data):
        raise ValueError("truncated image at %d" % offset)
    width, height, depth = struct.unpack_from(">hhh", data, offset + 4)
    image_data = _be32(data, offset + 10)
    if width <= 0 or height <= 0 or not 1 <= depth <= 8:
        raise ValueError("bad image geometry at %d" % offset)
    offset += 20
    if image_data:
        row_bytes = ((width + 15) // 16) * 2
        nbytes = row_bytes * height * depth
        if offset + nbytes > len(data):
            raise ValueError("truncated image planes at %d" % offset)
        offset += nbytes
    return offset


def read_classic_tooltypes(data, allow_trailing=False):
    """Read ToolTypes the way icon.library reads a classic DiskObject.

    Pointer fields are presence markers. Bodies follow the 78-byte header
    in order: DrawerData, render Image, select Image, DefaultTool,
    ToolTypes, ToolWindow. ToolTypes are a longword of (count + 1) * 4,
    then length-prefixed NUL-terminated strings.
    """
    if len(data) < 78 or data[0:2] != b"\xe3\x10" or data[2:4] != b"\x00\x01":
        raise ValueError("not a classic DiskObject")
    render = _be32(data, 22)
    select = _be32(data, 26)
    default_tool = _be32(data, 50)
    tooltypes = _be32(data, 54)
    drawer = _be32(data, 66)
    tool_window = _be32(data, 70)
    if tooltypes == 0:
        raise ValueError("icon has no tooltypes")
    offset = 78
    if drawer:
        if offset + 56 > len(data):
            raise ValueError("truncated DrawerData")
        offset += 56
    if render:
        offset = _skip_image(data, offset)
    if select:
        offset = _skip_image(data, offset)
    if default_tool:
        offset = _skip_counted_string(data, offset)
    if offset + 4 > len(data):
        raise ValueError("truncated tooltype table")
    header = _be32(data, offset)
    if header < 8 or header % 4 != 0 or header > 4096:
        raise ValueError("tooltype table size %d is not a classic count" % header)
    count = header // 4 - 1
    offset += 4
    strings = []
    for _ in range(count):
        if offset + 4 > len(data):
            raise ValueError("truncated tooltype")
        length = _be32(data, offset)
        end = offset + 4 + length
        if length < 2 or end > len(data) or data[end - 1] != 0:
            raise ValueError("tooltype is not a length-prefixed string")
        strings.append(data[offset + 4:end - 1].decode("latin-1"))
        offset = end
    if tool_window:
        offset = _skip_counted_string(data, offset)
    if not allow_trailing and offset != len(data):
        raise ValueError(
            "trailing %d bytes after classic bodies" % (len(data) - offset)
        )
    return strings


class RepoToolingTests(unittest.TestCase):
    def read(self, relpath):
        return (ROOT / relpath).read_text(encoding="utf-8")

    def test_root_makefile_exposes_common_entrypoints(self):
        text = self.read("Makefile")
        for target in (
            "build-all:",
            "package-local:",
            "check-release:",
            "quality:",
            "rtg-tests:",
            "net-tests:",
            "ZZNetStats:",
            "ZZDiag:",
            "ZZCapture:",
        ):
            self.assertIn(target, text)

    def test_shared_hardware_header_is_used_by_small_tools(self):
        header = self.read("include/zz9000_hw.h")
        self.assertIn("ZZ9000_MNT_MANUFACTURER", header)
        self.assertIn("ZZ_REG_VIDEOCAP_STATS", header)
        self.assertIn("zz9000_find_board", header)

        for relpath in (
            "ZZFwUpdate/ZZFwUpdate.c",
            "ZZScanlines/ZZScanlines.c",
            "net/ZZNetStats/ZZNetStats.c",
            "ZZDiag/ZZDiag.c",
            "ZZCapture/ZZCapture.c",
        ):
            self.assertIn('#include "zz9000_hw.h"', self.read(relpath))

    def test_live_videocap_contract_has_one_shared_definition(self):
        header = self.read("include/zz9000_hw.h")
        model = self.read("common/zz_vcap_live.c")
        test_stub = self.read("common/tests/stubs/zz9000_hw.h")

        for token in (
            "ZZ_VCAP_LIVE_CAPABILITY",
            "ZZ_VCAP_LIVE_STATUS",
            "ZZ_VCAP_LIVE_APPLIED_RAW",
            "ZZ_VCAP_LIVE_EFFECTIVE_CROP",
            "ZZ_VCAP_LIVE_STAGED_RAW_HI",
            "ZZ_VCAP_LIVE_STAGED_RAW_LO",
            "ZZ_VCAP_LIVE_COMMIT",
            "ZZ_VCAP_LIVE_CAPABILITY_VALUE",
            "ZZ_VCAP_LIVE_COMMIT_TOKEN",
        ):
            self.assertIn(token, header)
            self.assertIn(token, test_stub)
            self.assertNotIn(f"#define {token}", model)

    CFG_SOURCES = (
        pathlib.Path("ZZ9000.CFG"),
        pathlib.Path("docs/configuration.md"),
        pathlib.Path("ZZ9000_proto.sdk/ZZ9000OS/src/zz_config.c"),
    )

    def cfg_firmware_root(self):
        candidates = (
            pathlib.Path(os.environ.get("ZZ9K_FIRMWARE_DIR", "")),
            ROOT.parent / "zz9000-firmware",
            ROOT / "zz9000-firmware",
        )
        firmware_root = next(
            (path for path in candidates if (path / "ZZ9000.CFG").is_file()),
            None,
        )
        if firmware_root is None:
            self.skipTest("companion zz9000-firmware checkout unavailable")
        return firmware_root

    def copy_cfg_sources(self, firmware_root, fixture):
        for relpath in self.CFG_SOURCES:
            destination = fixture / relpath
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(firmware_root / relpath, destination)

    def run_cfg_guard(self, fixture):
        return subprocess.run(
            ["sh", str(ROOT / "tools/check-cfg-keys.sh"), str(fixture)],
            cwd=ROOT,
            text=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            check=False,
        )

    def test_cfg_guard_rejects_guide_key_drift(self):
        # The guide writes the per-scene audio keys as grammar rows; a key
        # dropped from one must still be reported for every scene.
        firmware_root = self.cfg_firmware_root()
        cases = (
            (", `_eq89`", "", "audio_scene7_eq89"),
            ("through `_nm8`", "through `_nm7`", "audio_scene0_nm8"),
            ("| `audio_scene<N>_pan` |", "| `audio_scene_pan_gone` |",
             "audio_scene3_pan"),
        )
        for old, new, missing in cases:
            with self.subTest(missing=missing), \
                    tempfile.TemporaryDirectory() as tmp:
                fixture = pathlib.Path(tmp)
                self.copy_cfg_sources(firmware_root, fixture)
                guide = fixture / "docs/configuration.md"
                text = guide.read_text(encoding="utf-8")
                self.assertIn(old, text)
                guide.write_text(text.replace(old, new, 1), encoding="utf-8")

                result = self.run_cfg_guard(fixture)
                self.assertEqual(1, result.returncode, result.stdout)
                self.assertIn("MISSING from the configuration guide",
                              result.stdout)
                self.assertIn(missing, result.stdout)

    def test_cfg_guard_rejects_profile_value_drift(self):
        firmware_root = self.cfg_firmware_root()
        marker = "#   filtered_ntsc_exact -"

        for label in ("missing", "extra"):
            with self.subTest(label=label), tempfile.TemporaryDirectory() as tmp:
                fixture = pathlib.Path(tmp)
                self.copy_cfg_sources(firmware_root, fixture)

                sample = fixture / "ZZ9000.CFG"
                text = sample.read_text(encoding="utf-8")
                self.assertIn(marker, text)
                profile_line = next(
                    line for line in text.splitlines(keepends=True)
                    if line.startswith(marker)
                )
                replacement = "" if label == "missing" else (
                    profile_line +
                    "#   unexpected_profile    - parity-guard fixture\n"
                )
                sample.write_text(
                    text.replace(profile_line, replacement, 1),
                    encoding="utf-8",
                )

                result = self.run_cfg_guard(fixture)
                self.assertEqual(1, result.returncode, result.stdout)
                self.assertIn("videocap_profile values", result.stdout)

    def test_zztop_icon_grants_asl_sized_stack(self):
        """do_StackSize is the last header LONG at offset 74 (do_Type is a
        UBYTE and Amiga pointers are 2-aligned, so the DiskObject header is
        78 bytes). The firmware-update handler nests the ASL requester and
        EasyRequest; an 8 KiB icon stack Guru'd ZZTop with 8000 0004 on
        upload (zz9000-drivers #84)."""
        import struct

        for relpath in ("ZZTop/ZZTop.info",
                        "installer/ZZ9000Installer/Tools/ZZTop.info"):
            data = (ROOT / relpath).read_bytes()
            self.assertEqual(0xE310, struct.unpack(">H", data[0:2])[0])
            self.assertGreaterEqual(
                struct.unpack(">l", data[74:78])[0], 16384,
                "%s must grant at least 16 KiB of stack" % relpath)

    def test_zzdiag_capture_dump_has_fixed_header_and_size_gate(self):
        text = self.read("ZZDiag/ZZDiag.c")
        self.assertIn('"P6\\n1280 320\\n255\\n"', text)
        self.assertIn("DeleteFile((CONST_STRPTR)path)", text)
        self.assertIn("Seek(file, 0, OFFSET_END)", text)
        self.assertNotIn('sprintf(header, "P6', text)

        capture_block = text.index("if (capture_path) {")
        aperture_guard = text.index("if (board.zorro_version != 3)",
                                    capture_block)
        probe = text.index("arm_videocap_probe(board.address)",
                           capture_block)
        self.assertLess(aperture_guard, probe)

    def test_zzdiag_compares_pre_ddr_probe_with_capture_memory(self):
        text = self.read("ZZDiag/ZZDiag.c")
        header = self.read("include/zz9000_hw.h")
        self.assertIn("ZZ_REG_VCAP_PROBE_DATA_BASE", header)
        self.assertIn("ZZ_REG_VCAP_PROBE_SAMPLER_DATA_BASE", header)
        self.assertIn("ZZ_REG_VCAP_PROBE_OWNER_BASE", header)
        self.assertIn("ZZ_REG_VCAP_PRE_CROP_PROBE_DATA_BASE", header)
        self.assertIn("ZZ_REG_VCAP_PRE_CROP_PROBE_META", header)
        self.assertIn("ZZ_REG_VCAP_PROBE_CONTROL", header)
        self.assertIn("arm_videocap_probe", text)
        self.assertIn("print_videocap_probe_comparison", text)
        self.assertIn("VideoCapProbeMatch", text)
        self.assertIn("VideoCapSamplerMatch", text)
        self.assertIn("VideoCapSamplerFirst", text)
        self.assertIn("VideoCapSamplerShift+1", text)
        self.assertIn("VideoCapSamplerShift-1", text)
        self.assertIn("later live DDR differs (advisory)", text)
        self.assertIn("VideoCapPreCropTarget", text)
        self.assertIn("VideoCapPreCropTransitions", text)
        self.assertIn("VideoCapPreCrop[", text)
        self.assertIn("VideoCapOwnerStable", text)
        self.assertIn("ZZ_VCAP_PROBE_TARGET_X", header)
        self.assertIn("928U", header)
        self.assertIn("ZZ_VCAP_PROBE_SOURCE_X", header)
        self.assertIn("928U", header)

    def test_z2_aperture_handshake_uses_board_offsets_and_two_sided_gate(self):
        abi = self.read("include/zz9000_aperture.h")
        driver = self.read("rtg/mntgfx-gcc.c")
        diag = self.read("ZZDiag/ZZDiag.c")

        self.assertIn("ZZ_REG_Z2_APERTURE_INFO_HI 0x111cUL", abi)
        self.assertIn("ZZ_REG_Z2_APERTURE_INFO_LO 0x111eUL", abi)
        self.assertIn("ZZ_FW_CAP_Z2_APERTURE_LAYOUT", abi)
        self.assertIn("zz_z2_aperture_negotiate(aperture_info", driver)
        self.assertIn("aperture_status == ZZ_APERTURE_VALID", driver)
        # Generation-aware acknowledgement (PR #74 review): the
        # driver must echo the descriptor's own generation token.
        self.assertIn("zz_z2_aperture_ack_token(aperture_info)", driver)
        self.assertIn("ZZ_CARD_DATA_TEMPLATE_OFFSET", driver)
        self.assertNotIn("zz_template_addr = b->MemorySize", driver)
        self.assertIn("AutoConfigBoardSize", diag)
        self.assertIn("INVALID (descriptor/profile/AutoConfig mismatch)", diag)


    def test_ahi_z2_fabric_grants_stay_in_direct_ring_reservation(self):
        header = self.read("ahi/driver/zz9000ax-ahi.h")
        source = self.read("ahi/driver/zz9000ax-ahi.c")
        alloc = source[
            source.index("intAHIsub_AllocAudio"):
            source.index("static void __attribute__((used)) intAHIsub_FreeAudio")
        ]
        range_start = source.index("static int fabric_grant_range_valid")
        acquire_start = source.index(
            "static int fabric_lease_acquire", range_start
        )
        range_check = source[range_start:acquire_start]
        acquire = source[
            acquire_start:
            source.index("static void fabric_lease_release", acquire_start)
        ]
        self.assertIn("ZZ_Z2_APERTURE_INFO_GENERATION_2", alloc)
        self.assertIn("ZZ_Z2_DIRECT_RING_RESERVE_SIZE", alloc)
        self.assertIn("layout.host_window.base + layout.host_window.size",
                      alloc)
        self.assertIn("ahi_data->z2_direct_ring_base = direct_base;", alloc)
        self.assertIn("ahi_data->z2_direct_ring_size = direct_size;", alloc)
        self.assertIn("zorro != 2 ||", alloc)
        self.assertIn("size > ahi_data->z2_direct_ring_size", range_check)
        self.assertIn("offset < ahi_data->z2_direct_ring_base", range_check)
        self.assertIn(
            "offset - ahi_data->z2_direct_ring_base <=", range_check
        )
        self.assertEqual(2, acquire.count("fabric_grant_range_valid("))
        self.assertIn("session->grant.ring_offset", acquire)
        self.assertIn("session->grant.control_offset", acquire)
        self.assertIn(
            "ring_capacity >\n"
            "            Z9AXBase->hw_size - session->grant.ring_offset",
            acquire
        )
        self.assertIn(
            "Z9AXBase->hw_size - session->grant.control_offset",
            acquire
        )
        self.assertNotIn(
            "session->grant.ring_offset +\n"
            "                session->grant.ring_capacity",
            acquire
        )
        invalid = acquire.index("/* Unusable grant:")
        pending = acquire.index(
            "if (ahi_data->lease_release_pending)", invalid
        )
        self.assertIn("fabric_lease_release(ahi_data);",
                      acquire[invalid:pending])
        self.assertNotIn("(void)ZZ9KCall", acquire[invalid:pending])
        timeout = acquire.index("if (status == ZZ9K_STATUS_TIMEOUT)")
        timeout_return = acquire.index("return 0;", timeout)
        next_slot = acquire.index("continue;", timeout)
        self.assertLess(timeout_return, next_slot)
        self.assertIn(
            "ahi_data->lease_acquire_uncertain = 1U;",
            acquire[timeout:timeout_return]
        )
        self.assertIn(
            "GetSysTime(&ahi_data->lease_retry_deadline);",
            acquire[timeout:timeout_return]
        )

    def test_ahi_fabric_disable_and_stop_preserve_timeline_boundaries(self):
        source = self.read("ahi/driver/zz9000ax-ahi.c")
        pump = source[
            source.index("static void fabric_lease_pump"):
            source.index("static void fabric_timer_post")
        ]
        worker = source[
            source.index("void WorkerProcess()"):
            source.index("static int fabric_grant_range_valid")
        ]
        stop = source[
            source.index("intAHIsub_Stop"):
            source.index("intAHIsub_Start")
        ]
        start = source[
            source.index("intAHIsub_Start"):
            source.index("intAHIsub_GetAttr")
        ]
        acquire_fn = source.index(
            "static int fabric_lease_acquire("
            "struct z9ax *ahi_data, uint32_t mix_freq)\n{"
        )
        release_start = source.index(
            "static void fabric_lease_release", acquire_fn
        )
        release_fn = source[
            release_start:source.index("intAHIsub_AllocAudio", release_start)
        ]
        free_audio = source[
            source.index("intAHIsub_FreeAudio"):
            source.index("intAHIsub_Stop")
        ]
        self.assertIn("ahi_data->disable_cnt == 0U", pump)
        self.assertLess(
            pump.index("ahi_data->disable_cnt == 0U"),
            pump.index("software_player_tick(ahi_data, AudioCtrl)")
        )
        self.assertIn("ahi_data->lease_accum_fill = 0U;", stop)
        self.assertIn("fabric_lease_release(ahi_data);", stop)
        self.assertNotIn("ZZ9K_AUDIO_RING_PRODUCER_FLAG_PAUSED", stop)
        self.assertIn(
            "!ahi_data->record_stop && ahi_data->disable_cnt == 0U",
            worker
        )
        recovery_snapshot = pump.index(
            "recovery_generation = ahi_data->play_transport_generation;"
        )
        acquire = pump.index("fabric_lease_acquire(", recovery_snapshot)
        generation_check = pump.index(
            "ahi_data->play_transport_generation !=", acquire
        )
        release = pump.index(
            "fabric_lease_release(ahi_data);", generation_check
        )
        recovery_unlock = pump.index(
            "ahi_data->lease_acquire_in_progress = 0U;", release
        )
        recovered_log = pump.index("fabric lease recovered", release)
        self.assertLess(recovery_snapshot, acquire)
        self.assertLess(acquire, generation_check)
        self.assertLess(generation_check, release)
        self.assertLess(release, recovery_unlock)
        self.assertLess(recovery_unlock, recovered_log)
        header = self.read("ahi/driver/zz9000ax-ahi.h")
        self.assertIn("uint32_t play_transport_generation;", header)
        self.assertIn("uint8_t lease_acquire_in_progress;", header)
        self.assertIn("uint8_t lease_release_pending;", header)
        self.assertIn("uint32_t lease_release_slot;", header)
        self.assertIn("uint32_t lease_release_generation;", header)
        self.assertIn("uint8_t lease_release_in_progress;", header)
        self.assertIn("uint8_t lease_acquire_uncertain;", header)
        self.assertIn("ahi_data->lease_release_in_progress ||", start)
        self.assertIn("ahi_data->lease_acquire_uncertain ||", start)
        final_release = free_audio.index("fabric_lease_release(ahi_data);")
        worker_stop = free_audio.index("SIGBREAKF_CTRL_C", final_release)
        self.assertLess(final_release, worker_stop)
        self.assertIn("release_attempt < 3U", free_audio)
        self.assertIn("if (ahi_data->lease_release_in_progress)", release_fn)
        self.assertIn("if (ahi_data->lease_release_pending)", pump)
        self.assertIn("ahi_data->lease_release_pending ||", start)
        self.assertIn(
            "status = ZZ9KCall(&request, &reply", release_fn
        )
        self.assertIn("if (status != ZZ9K_STATUS_OK)", release_fn)
        status_check = release_fn.index("if (status != ZZ9K_STATUS_OK)")
        clear_pending = release_fn.index(
            "ahi_data->lease_release_pending = 0U;", status_check
        )
        self.assertNotIn(
            "lease_release_pending = 0U;",
            release_fn[status_check:clear_pending]
        )
        self.assertIn("if (ahi_data->lease_acquire_in_progress)", pump)
        self.assertIn("ahi_data->lease_acquire_in_progress = 1U;", pump)
        self.assertIn("ahi_data->lease_acquire_in_progress = 0U;", pump)
        self.assertIn("ahi_data->lease_acquire_in_progress) {", start)
        self.assertIn("ahi_data->play_transport_generation++;", stop)
        snapshot = start.index(
            "start_generation = ahi_data->play_transport_generation;"
        )
        start_acquire = start.index("fabric_lease_acquire(", snapshot)
        generation_check = start.index(
            "ahi_data->play_transport_generation != start_generation",
            start_acquire
        )
        start_release = start.index(
            "fabric_lease_release(ahi_data);", generation_check
        )
        start_unlock = start.index(
            "ahi_data->lease_acquire_in_progress = 0U;", start_release
        )
        clear_stop = start.index("ahi_data->play_stop = 0;", start_release)
        self.assertLess(snapshot, start_acquire)
        self.assertLess(start_acquire, generation_check)
        self.assertLess(generation_check, start_release)
        self.assertLess(start_release, start_unlock)
        self.assertLess(start_unlock, clear_stop)
        self.assertIn(
            "(!(flags & AHISF_PLAY) || result == AHIE_OK)", start
        )

    def test_build_scripts_have_shebangs_and_use_common_docker_image(self):
        scripts = (
            "tools/amiga-docker.sh",
            "tools/build-all.sh",
            "tools/package-local.sh",
            "tools/check-release.sh",
            "tools/check-quality.sh",
            "usb-poseidon/build.sh",
            "sd-boot/build.sh",
            "ZZDiag/build.sh",
            "ZZCapture/build.sh",
        )
        for relpath in scripts:
            path = ROOT / relpath
            first_line = path.read_text(encoding="utf-8").splitlines()[0]
            self.assertTrue(first_line.startswith("#!"), relpath)

        # The compiler image is pinned once, in amiga-docker.sh. Workflow
        # files must not name it: CI builds through the wrapper, and the m68k
        # toolchain update workflow moves the pin with a token that may not
        # change workflow files.
        image = re.search(r"image=\$\{AMIGA_IMAGE:-([^}]+)\}",
                          self.read("tools/amiga-docker.sh"))
        self.assertIsNotNone(image)
        self.assertIn("@sha256:", image.group(1))
        for workflow in sorted((ROOT / ".github" / "workflows").glob("*.yml")):
            self.assertNotIn("@sha256:", workflow.read_text(encoding="utf-8"),
                             workflow.name)

    def test_ci_runs_host_checks_and_builds_diagnostics(self):
        ci = self.read(".github/workflows/ci.yml")
        self.assertIn("host-checks:", ci)
        self.assertIn("make rtg-tests", ci)
        self.assertIn("make -C net/tests test", ci)
        self.assertIn("ZZDiag:", ci)
        self.assertIn("ZZDiag/ZZDiag", ci)
        self.assertIn("zzcapture:", ci)
        self.assertIn("make ZZCapture", ci)
        self.assertIn("ZZCapture/ZZCapture", ci)

    def test_ci_checks_matching_firmware_branch_with_master_fallback(self):
        ci = self.read(".github/workflows/ci.yml")
        self.assertIn("id: firmware-ref", ci)
        self.assertIn("git ls-remote --exit-code --heads", ci)
        self.assertIn('"refs/heads/$CANDIDATE_REF"', ci)
        self.assertIn("firmware_ref=master", ci)
        self.assertIn("ref: ${{ steps.firmware-ref.outputs.ref }}", ci)

    def test_ci_audio_jobs_use_build_scripts(self):
        ci = self.read(".github/workflows/ci.yml")
        # mhi/build.sh, ahi/driver/build.sh and ZZTop/build-gcc.sh stage
        # zz9k headers (via tools/stage-zz9k-headers.sh, cloning the SDK
        # at the pinned sdk/SDK_REF when no sibling checkout exists)
        # before re-execing into docker themselves, so CI calls all
        # three host-side.
        self.assertIn("mhi/build.sh", ci)
        self.assertNotIn("tools/amiga-docker.sh mhi ", ci)
        self.assertIn("ahi/driver/build.sh", ci)
        self.assertNotIn("tools/amiga-docker.sh ahi/driver ", ci)
        self.assertIn("ZZTop/build-gcc.sh", ci)
        self.assertIn("tools/amiga-docker.sh ahi/duplextest ./build.sh", ci)
        self.assertIn("tools/amiga-docker.sh ahi/voicetest ./build.sh", ci)

    def test_release_script_mentions_every_packaged_artifact(self):
        script = self.read("tools/check-release.sh")
        for artifact in (
            "ZZ9000.card",
            "ZZ9000Net.device",
            "zz9000ax.audio",
            "mhizz9000.library",
            "zzusbhw.device",
            "ZZTop",
            "ZZScanlines",
            "ZZGamma",
            "ZZFwUpdate",
            "ZZNetStats",
            "ZZDiag",
            "ZZCapture",
            "ZZMigrateIcon",
            "aar-run",
            "zz9k.library",
            "aar.library",
            "mpega.library",
            "zz9k-picture.datatype",
            "amissl_v362.library",
            "amissl_v41x.library",
        ):
            self.assertIn(artifact, script)

    def test_shell_scripts_parse(self):
        scripts = (
            "tools/amiga-docker.sh",
            "tools/build-all.sh",
            "tools/package-local.sh",
            "tools/check-release.sh",
            "tools/check-quality.sh",
            "tools/stage-zz9k-headers.sh",
            "rtg/build.sh",
            "net/build.sh",
            "usb-poseidon/build.sh",
            "sd-boot/build.sh",
            "ZZDiag/build.sh",
            "ZZCapture/build.sh",
            "ahi/duplextest/build.sh",
            "ahi/voicetest/build.sh",
            "sdk/build.sh",
            "amissl/build.sh",
        )
        for relpath in scripts:
            subprocess.run(["sh", "-n", str(ROOT / relpath)], check=True)

    def _stage_engine_tree(self, tmp, engine_includes):
        """A minimal firmware checkout: an sdk/ subtree and the engine."""
        sdk = pathlib.Path(tmp) / "sdk"
        engine = pathlib.Path(tmp) / "ZZ9000_proto.sdk" / "ZZ9000OS" / "src"
        for rel in (
            "include/zz9k/voice.h",
            "host/include/zz9k/request.h",
            "amiga/include/zz9k/library.h",
            "amiga/include/proto/zz9k.h",
            "amiga/include/clib/zz9k_protos.h",
        ):
            (sdk / rel).parent.mkdir(parents=True, exist_ok=True)
            (sdk / rel).write_text("/* stub */\n")
        engine.mkdir(parents=True)
        (engine / "audio_voice.h").write_text("/* header */\n")
        source = '#include "audio_voice.h"\r\n'
        for name in engine_includes:
            source += '#include "%s"\r\n' % name
        source += "#include <string.h>\n"
        (engine / "audio_voice.c").write_text(source)
        return sdk, engine

    def test_stage_headers_stages_the_local_includes_of_the_engine(self):
        with tempfile.TemporaryDirectory() as tmp:
            sdk, engine = self._stage_engine_tree(tmp, ["audio_reduce_table.h"])
            (engine / "audio_reduce_table.h").write_text("/* taps */\n")
            stage = pathlib.Path(tmp) / "stage"
            subprocess.run(
                ["sh", str(ROOT / "tools/stage-zz9k-headers.sh"), str(stage), str(ROOT)],
                check=True,
                env={**os.environ, "ZZ9000_SDK": str(sdk)},
            )
            for name in ("audio_voice.c", "audio_voice.h", "audio_reduce_table.h"):
                self.assertTrue((stage / "engine" / name).is_file(), name)
            self.assertTrue((stage / "zz9k" / "voice.h").is_file())

    def test_stage_headers_fails_on_an_engine_include_that_is_missing(self):
        with tempfile.TemporaryDirectory() as tmp:
            sdk, _engine = self._stage_engine_tree(tmp, ["audio_reduce_table.h"])
            stage = pathlib.Path(tmp) / "stage"
            result = subprocess.run(
                ["sh", str(ROOT / "tools/stage-zz9k-headers.sh"), str(stage), str(ROOT)],
                env={**os.environ, "ZZ9000_SDK": str(sdk)},
                stderr=subprocess.PIPE,
            )
            self.assertNotEqual(0, result.returncode)
            self.assertIn(b"audio_reduce_table.h", result.stderr)

    def test_create_lha_rejects_names_longer_than_amigaos_allows(self):
        # FFS keeps 30 characters of a name; extraction on the Amiga cuts the
        # rest off and separates an icon from its file.
        with tempfile.TemporaryDirectory() as tmp:
            tmp = pathlib.Path(tmp)
            bindir = tmp / "bin"
            bindir.mkdir()
            fake_lha = bindir / "lha"
            fake_lha.write_text("#!/bin/sh\nexit 0\n", newline="\n")
            fake_lha.chmod(0o755)
            package = tmp / "pkg"
            package.mkdir()
            fits = "a" * 25 + ".info"
            (package / fits).write_bytes(b"")
            env = {**os.environ,
                   "PATH": str(bindir) + os.pathsep + os.environ["PATH"]}

            def create():
                return subprocess.run(
                    ["sh", str(ROOT / "tools/create-lha.sh"), "out.lha", "pkg"],
                    cwd=tmp,
                    env=env,
                    text=True,
                    stderr=subprocess.PIPE,
                )

            self.assertEqual(0, create().returncode)
            too_long = "b" * 26 + ".info"
            (package / too_long).write_bytes(b"")
            result = create()
            self.assertNotEqual(0, result.returncode)
            self.assertIn(too_long, result.stderr)
            self.assertNotIn(fits, result.stderr)

    def test_shell_scripts_avoid_ci_shellcheck_patterns(self):
        bad_cdpath = []
        # Enumerate tracked files rather than walking the tree: CI checks the
        # firmware repo out inside this workspace (check-cfg-keys.sh needs it),
        # and rglob would lint that repo's scripts against this repo's rules.
        tracked = subprocess.check_output(
            ["git", "ls-files", "*.sh"], cwd=ROOT, text=True
        ).splitlines()
        for relpath in tracked:
            path = ROOT / relpath
            text = path.read_text(encoding="utf-8")
            if "CDPATH= cd" in text:
                bad_cdpath.append(relpath)

        self.assertEqual([], bad_cdpath)

    def test_sd_boot_header_generation_does_not_require_xxd(self):
        script = self.read("sd-boot/build.sh")
        self.assertNotIn("xxd", script)
        self.assertIn("od -An -tx1", script)

    def test_build_outputs_are_not_tracked(self):
        tracked = subprocess.check_output(
            ["git", "ls-files"], cwd=ROOT, text=True
        ).splitlines()
        artifacts = [
            path for path in tracked if path in GENERATED_ARTIFACT_PATHS
        ]
        self.assertEqual([], artifacts)

    def test_release_gate_matches_generated_artifact_policy(self):
        script = self.read("tools/check-release.sh")
        tracked_block = script.split("tracked_artifacts=$(", 1)[1]
        path_block = tracked_block.split("for path in \\", 1)[1]
        path_block = path_block.split("\n    do", 1)[0]
        release_paths = set()

        for line in path_block.splitlines():
            path = line.strip()
            if path.endswith("\\"):
                path = path[:-1].rstrip()
            if path:
                release_paths.add(path)

        self.assertEqual(set(GENERATED_ARTIFACT_PATHS), release_paths)

    def test_installer_string_literals_fit_classic_installer_limit(self):
        script = self.read("installer/ZZ9000Installer/Install ZZ9000")
        violations = []

        for match in re.finditer(r'"(?:\\.|[^"\\])*"', script, re.DOTALL):
            payload = match.group(0)[1:-1].encode("utf-8")
            if len(payload) > 512:
                line = script.count("\n", 0, match.start()) + 1
                violations.append(f"line {line}: {len(payload)} bytes")

        self.assertEqual([], violations)

    def test_locally_packaged_tools_are_ignored(self):
        package_script = self.read("tools/package-local.sh")
        tools = (
            "ZZTop",
            "ZZScanlines",
            "ZZGamma",
            "ZZFwUpdate",
            "ZZNetStats",
            "ZZDiag",
            "ZZCapture",
            "ZZMigrateIcon",
            "aar-run",
            "aar-run.info",
            "zz9k-info",
            "zz9k-services",
            "ZZPlay",
            "ZZPlay.info",
            "ZZView",
            "ZZView.info",
            "zz9k-mp3",
            "zz9k-cryptobench",
            "zz9k-archive",
            "zz9k-blockstore",
        )
        placeholder = ROOT / "installer/ZZ9000Installer/Tools/.keep"

        self.assertTrue(placeholder.is_file())
        self.assertEqual(0, placeholder.stat().st_size)
        subprocess.run(
            ["git", "ls-files", "--error-unmatch", str(placeholder.relative_to(ROOT))],
            cwd=ROOT,
            check=True,
            stdout=subprocess.DEVNULL,
        )
        for tool in tools:
            self.assertIn(tool, package_script)
            subprocess.run(
                [
                    "git",
                    "check-ignore",
                    "--quiet",
                    f"installer/ZZ9000Installer/Tools/{tool}",
                ],
                cwd=ROOT,
                check=True,
            )

    def test_zzcapture_is_packaged_with_its_manual(self):
        ci = self.read(".github/workflows/ci.yml")
        package = self.read("tools/package-local.sh")
        installer = self.read("installer/ZZ9000Installer/Install ZZ9000")

        # The manual ships as an AmiGuide database generated from the
        # Markdown source at release-assembly time (SDK md2guide tool).
        for source in (ci, package):
            self.assertIn("Tools/ZZCapture", source)
            self.assertIn("make_guide ZZCapture/README.md ZZCapture", source)

        self.assertIn('(source "Tools/ZZCapture")', installer)
        self.assertIn("Docs/ZZCapture.guide", installer)

    def test_aar_run_travels_from_the_sdk_payload_to_the_installer(self):
        """aar-run is built and packaged by the firmware SDK, like ZZPlay.
        sdk/build.sh collects it with its icon and manual, the release gate
        checks them, both assembly paths stage them in the installer drawer
        and the installer installs them. The drivers repository builds no
        launcher of its own."""
        def norm(text):
            return " ".join(text.split())

        ci = norm(self.read(".github/workflows/ci.yml"))
        package = norm(self.read("tools/package-local.sh"))
        sdk_build = norm(self.read("sdk/build.sh"))
        gate = norm(self.read("tools/check-release.sh"))
        installer = self.read("installer/ZZ9000Installer/Install ZZ9000")

        for rel in self.AAR_RUN_PAYLOADS:
            self.assertIn('cp "$pkg/%s"' % rel, sdk_build)
            self.assertIn("check_file sdk/out/%s" % rel, gate)
        for source, root, out in ((package, "$inst", "sdk/out"),
                                  (ci, "$INST", "artifacts/sdk-payloads")):
            self.assertIn('install -Dm755 %s/C/aar-run "%s/Tools/aar-run"'
                          % (out, root), source)
            self.assertIn(
                'install -Dm644 %s/C/aar-run.info "%s/Tools/aar-run.info"'
                % (out, root), source)
            self.assertIn(
                'install -Dm644 %s/Docs/aar-run.guide "%s/Docs/aar-run.guide"'
                % (out, root), source)
            self.assertIn("--sibling aar-run.guide", source)

        self.assertIn('(source "Tools/aar-run")', installer)
        self.assertIn('(source "Docs/aar-run.guide")', installer)

    BLOCKSTORE_PAYLOADS = ("C/zz9k-blockstore", "Docs/zz9k-blockstore.guide")

    def test_zz9k_blockstore_travels_from_the_sdk_payload_to_the_installer(
            self):
        """zz9k-blockstore is built and packaged by the firmware SDK, like
        aar-run. sdk/build.sh collects it with its manual, the release gate
        checks both, both assembly paths stage them in the installer drawer
        and the installer installs the command with the zz9k tools and the
        manual next to sdk.guide. A hop that drops the manual leaves the
        tool installed with nothing explaining the SIZE syntax or the
        protected flag; a hop that drops the tool leaves the package unable
        to make the stores the 0.7 aar.library can open."""
        def norm(text):
            return " ".join(text.split())

        ci = norm(self.read(".github/workflows/ci.yml"))
        package = norm(self.read("tools/package-local.sh"))
        sdk_build = norm(self.read("sdk/build.sh"))
        gate = norm(self.read("tools/check-release.sh"))
        installer = self.read("installer/ZZ9000Installer/Install ZZ9000")

        _tool, manual = self.BLOCKSTORE_PAYLOADS
        for rel in self.BLOCKSTORE_PAYLOADS:
            self.assertIn("check_file sdk/out/%s" % rel, gate)
        self.assertIn('for tool in zz9k-info zz9k-services zz9k-mp3 '
                      'zz9k-cryptobench zz9k-archive zz9k-blockstore; do',
                      sdk_build)
        self.assertIn('cp "$pkg/C/$tool" "$out/C/"', sdk_build)
        self.assertIn('cp "$pkg/%s" "$out/Docs/"' % manual, sdk_build)
        for source, root, out in ((package, "$inst", "sdk/out"),
                                  (ci, "$INST", "artifacts/sdk-payloads")):
            self.assertIn('for tool in zz9k-info zz9k-services zz9k-mp3 '
                          'zz9k-cryptobench zz9k-archive zz9k-blockstore; do',
                          source)
            self.assertIn('install -Dm755 "%s/C/$tool" "%s/Tools/$tool"'
                          % (out, root), source)
            self.assertIn(
                'install -Dm644 %s/Docs/zz9k-blockstore.guide '
                '"%s/Docs/zz9k-blockstore.guide"' % (out, root), source)

        # The command goes to C: with the other zz9k tools through the
        # pattern; the manual is a step of its own.
        self.assertIn('(pattern "zz9k-#?")', installer)
        self.assertIn("zz9k-blockstore manages the disk images ARM apps open "
                      "as block stores", installer)
        self.assertIn('(source "Docs/zz9k-blockstore.guide")', installer)

    VIEW_PAYLOADS = ("C/ZZView", "C/ZZView.info")

    def test_ci_smokes_aar_run_from_the_sdk_payload(self):
        ci = self.read(".github/workflows/ci.yml")
        smoke = ci.split("\n  m68k-smoke:", 1)[1].split("\n  sdk:", 1)[0]

        self.assertRegex(smoke, r"needs: \[[^\]]*\bsdk\b")
        self.assertIn("name: sdk-payloads", smoke)
        self.assertIn("artifacts/sdk-payloads/C/aar-run", smoke)

    def test_zzrun_is_removed_from_the_tree(self):
        """The launcher moved to the aar repository as aar-run and was never
        released under its old name, so no alias or leftover stays."""
        for rel in ("ZZRun", "tools/make-zzrun-icon.py",
                    "installer/ZZ9000Installer/Tools/ZZRun.info"):
            self.assertFalse((ROOT / rel).exists(), rel)

        this = pathlib.Path(__file__).resolve().relative_to(ROOT).as_posix()
        tracked = subprocess.check_output(
            ["git", "ls-files"], cwd=ROOT, text=True
        ).splitlines()
        offenders = []
        for rel in tracked:
            path = ROOT / rel
            if rel == this or not path.is_file():
                continue
            if b"zzrun" in path.read_bytes().lower():
                offenders.append(rel)
        self.assertEqual([], offenders)

    def test_aar_library_travels_from_the_sdk_build_to_the_installer(self):
        """aar.library is built by the firmware SDK package like
        zz9k.library, collected by sdk/build.sh, installed into the
        release drawer, checked by the release gate and offered by the
        installer."""
        ci = self.read(".github/workflows/ci.yml")
        package = self.read("tools/package-local.sh")
        sdk_build = self.read("sdk/build.sh")
        gate = self.read("tools/check-release.sh")
        installer = self.read("installer/ZZ9000Installer/Install ZZ9000")

        self.assertIn('cp "$pkg/Libs/aar.library"', sdk_build)
        self.assertIn("sdk/out/Libs/aar.library", package)
        self.assertIn('"$inst/Libs/aar.library"', package)
        self.assertIn("check_file sdk/out/Libs/aar.library", gate)
        self.assertIn("artifacts/sdk-payloads/Libs/aar.library", ci)
        self.assertIn('"$INST/Libs/aar.library"', ci)
        self.assertIn('(source "Libs/aar.library")', installer)

    def test_build_notes_do_not_name_the_old_aar_transport_module(self):
        for rel in ("tools/build-all.sh", "sdk/README.md"):
            text = self.read(rel)
            self.assertNotIn("aar_xport", text, rel)
            self.assertNotIn("zzapp_proto", text, rel)

    def test_audio_stack_uses_shared_ax_header(self):
        header = self.read("include/zz9000_ax.h")
        for token in (
            "ZZ_AX_BYTES_PER_PERIOD",
            "ZZ_AX_AUDIO_BUFSZ",
            "ZZ_AX_INT2_ENV",
            "ZZ_AX_IRQ_NAME_AHI",
            "ZZ_AX_IRQ_NAME_AHI_FABRIC",
            "ZZ_AX_IRQ_NAME_MHI",
            "ZZ_AX_AP_DSP_SET_VOLUMES",
        ):
            self.assertIn(token, header)

        for relpath in (
            "ahi/driver/zz9000ax-ahi.c",
            "mhi/mhizz9000.c",
        ):
            source = self.read(relpath)
            self.assertIn('#include "zz9000_ax.h"', source)
            self.assertNotIn("#define ZZ_BYTES_PER_PERIOD", source)
            self.assertNotIn("#define AUDIO_BUFSZ", source)
            self.assertNotIn("#define REG_ZZ_AUDIO_CONFIG", source)
            # R11 removed ZZ9K_MIX_LEVELS outright: the value-reading
            # helper is gone, and the only permitted literal is the
            # existence probe feeding the one-line ignore warning.
            self.assertNotIn("read_mix_levels_env", source)
            self.assertNotIn("ZZ9K_MIX_LEVELS C040", source)
            self.assertEqual(
                1, source.count('"ENV:ZZ9K_MIX_LEVELS"'),
                "ZZ9K_MIX_LEVELS may appear only as the warning probe",
            )
            self.assertIn("is ignored", source)

    def test_audio_owners_issue_no_dsp_param_stamps(self):
        """R4/U6: DSP stamps are gated on the absent capability.

        The master chain (LPF, mixer volume, EQ) belongs to the firmware
        scene module on control-plane firmware; drivers act as
        control-plane clients gated on ZZ9K_CAP_AUDIO_CONTROL,
        submitting a neutral source trim through the trim opcode and
        re-submitting it at release. The legacy anti-alias LPF stamps
        exist ONLY on the absent-capability (old firmware) branch --
        never on the control-plane path -- and no mixer stamp exists
        on either path.
        """
        ahi = self.read("ahi/driver/zz9000ax-ahi.c")
        mhi = self.read("mhi/mhizz9000.c")

        # AHI: no mixer stamp and no NOLPF bypass anywhere; the LPF
        # stamp exists exactly once, inside the absent-capability
        # branch after the caps gate (never on the control-plane path).
        self.assertNotIn("read_mix_levels_env", ahi)
        self.assertNotIn("ZZ_AX_NOLPF_ENV", ahi)
        self.assertNotIn("ZZ_AX_AP_DSP_SET_VOLUMES", ahi)
        self.assertEqual(1, ahi.count("ZZ_AX_AP_DSP_SET_LOWPASS"))
        alloc = ahi[
            ahi.index("intAHIsub_AllocAudio"):ahi.index("intAHIsub_FreeAudio")
        ]
        caps_gate = alloc.index("caps.capability_bits & ZZ9K_CAP_AUDIO_CONTROL")
        submit = alloc.index("submit_source_trim()")
        absent_gate = alloc.index("if (!audio_control_capped)")
        stamp = alloc.index(
            "write_audio_param(hw_addr, ZZ_AX_AP_DSP_SET_LOWPASS")
        self.assertLess(caps_gate, submit)
        self.assertLess(submit, absent_gate)
        self.assertLess(absent_gate, stamp)

        # MHI: no mixer stamp anywhere, no DSP stamp at allocate or
        # release; the Play-start LPF stamp sits inside the
        # absent-capability branch.
        self.assertNotIn("read_mix_levels_env", mhi)
        self.assertNotIn("ZZ_AX_AP_DSP_SET_VOLUMES", mhi)
        self.assertEqual(1, mhi.count("ZZ_AX_AP_DSP_SET_LOWPASS"))
        mhi_alloc = mhi[
            mhi.index("APTR i_MHIAllocDecoder"):mhi.index("void i_MHIFreeDecoder")
        ]
        self.assertNotIn("setAudioParam", mhi_alloc)
        play = mhi[mhi.index("void i_MHIPlay"):mhi.index("void i_MHIStop")]
        absent_gate = play.index("if(!mp->audio_control_capped)")
        stamp = play.index("setAudioParam(mp, ZZ_AX_AP_DSP_SET_LOWPASS")
        self.assertLess(absent_gate, stamp)
        release = mhi[
            mhi.index("void i_MHIFreeDecoder"):mhi.index("BOOL i_MHIQueueBuffer")
        ]
        self.assertNotIn("setAudioParam", release)

        # Legacy selector/value/reset MMIO remains shared during
        # fabric-mode coexistence; both helpers must use the same Exec
        # task exclusion so their three writes cannot interleave.
        ahi_param = ahi[
            ahi.index("static inline void write_audio_param"):
            ahi.index("static BOOL recording_supported")
        ]
        mhi_param = mhi[
            mhi.index("static void setAudioParam"):
            mhi.index("// Firmware-authoritative control plane")
        ]
        for body in (ahi_param, mhi_param):
            forbid = body.index("Forbid();")
            selector = body.index("ZZ_REG_AUDIO_PARAM", forbid)
            value = body.index("ZZ_REG_AUDIO_VAL", selector)
            reset = body.rindex("ZZ_REG_AUDIO_PARAM")
            permit = body.index("Permit();", reset)
            self.assertLess(forbid, selector)
            self.assertLess(selector, value)
            self.assertLess(value, reset)
            self.assertLess(reset, permit)

        # Both drivers gate on the capability and submit the trim
        # (allocate and release).
        for source in (ahi, mhi):
            self.assertIn("ZZ9K_CAP_AUDIO_CONTROL", source)
            self.assertIn("(caps.capability_bits & ZZ9K_CAP_AUDIO_CONTROL)",
                          source)
            self.assertIn("submit_source_trim()", source)
            self.assertIn("ZZ9K_OP_AUDIO_TRIM_SUBMIT", source)
            self.assertIn("ZZ9K_AUDIO_BALANCE_NEUTRAL", source)

        # The app mixer API is legacy-only: master-chain SetParam writes
        # stay behind the absent-capability gate and report the
        # documented not-supported status on control-plane firmware.
        setparam = mhi[
            mhi.index("ULONG i_MHISetParam"):mhi.rindex("return MHIF_SUPPORTED;")
        ]
        self.assertIn("mp->audio_control_capped", setparam)
        self.assertIn("MHIF_UNSUPPORTED", setparam)

        # The per-consumer build-script gates fail fast when the staged
        # SDK predates the control-plane ABI.
        self.assertIn("ZZ9K_OP_AUDIO_TRIM_SUBMIT",
                      self.read("ahi/driver/build.sh"))
        self.assertIn("ZZ9K_OP_AUDIO_TRIM_SUBMIT",
                      self.read("mhi/build.sh"))
        self.assertIn("ZZ9K_OP_AUDIO_SCENE_SELECT",
                      self.read("ZZTop/build-gcc.sh"))

    def test_ahi_initializes_period_size_before_enabling_interrupt(self):
        source = self.read("ahi/driver/zz9000ax-ahi.c")
        assign = source.index("AudioCtrl->ahiac_BuffSamples =")
        start = source.index("intAHIsub_Start")
        self.assertLess(assign, start)

    def test_ahi_mhi_coexistence_uses_active_mode_token(self):
        header = self.read("include/zz9000_ax.h")
        ahi = self.read("ahi/driver/zz9000ax-ahi.c")
        mhi = self.read("mhi/mhizz9000.c")

        self.assertIn("ZZ_AX_IRQ_NAME_AHI_FABRIC", header)
        prepare = ahi[
            ahi.index("static void prepare_irq_struct"):
            ahi.index("static void install_irq_server_locked")
        ]
        install = ahi[
            ahi.index("static void install_irq_server_locked"):
            ahi.index("static uint16_t active_hw_interrupts")
        ]
        self.assertIn("ahi_data->fabric_mode", install)
        self.assertIn("ZZ_AX_IRQ_NAME_AHI_FABRIC", prepare)
        self.assertIn("ZZ_AX_IRQ_NAME_AHI", prepare)

        alloc = mhi[
            mhi.index("APTR i_MHIAllocDecoder"):
            mhi.index("void i_MHIFreeDecoder")
        ]
        self.assertIn("ahi_mode_locked(MHI_LibBase->flags)", alloc)
        self.assertIn("ahi_mode == MHI_AHI_MODE_LEGACY", alloc)
        self.assertNotIn("fabric_rate_capped", mhi)

        disable = mhi[
            mhi.index("static void disable_hw_audio"):
            mhi.index("static void unclaim_ownership_locked")
        ]
        guard = disable.index("ahi_mode_locked(mp->flags)")
        clear = disable.index("setRegister(mp, ZZ_REG_AUDIO_CONFIG, 0)")
        self.assertLess(guard, clear)
        self.assertIn("MHI_AHI_MODE_FABRIC", disable)

        hard_isr = mhi[
            mhi.index("ULONG cdev_isr"):
            mhi.index("// Initialise the Interrupt server nodes")
        ]
        self.assertNotIn("ZZ_REG_CONFIG", hard_isr)
        self.assertNotIn("Cause(", hard_isr)
        self.assertIn("return 0;", hard_isr)

    def test_mhi_zero_length_buffer_announces_eof(self):
        source = self.read("mhi/mhizz9000.c")
        body = source[
            source.index("BOOL i_MHIQueueBuffer"):
            source.index("APTR i_MHIGetEmpty")
        ]
        self.assertIn("static BOOL mhi_stream_eof", source)
        self.assertIn("ZZ9K_AUDIO_STREAM_FEED_EOF", source)
        feed_body = source[
            source.index("static BOOL mhi_stream_feed_eof_locked"):
            source.index("static BOOL mhi_stream_eof")
        ]
        self.assertIn("ZZ9K_AUDIO_STREAM_FEED_EOF", feed_body)
        eof_body = source[
            source.index("static BOOL mhi_stream_eof"):
            source.index("static BOOL mhi_stream_service_drain")
        ]
        self.assertIn("old_status == MHIF_OUT_OF_DATA", eof_body)
        self.assertIn("mp->Status = MHIF_PLAYING;", eof_body)
        self.assertLess(eof_body.index("mp->Status = MHIF_PLAYING;"),
                        eof_body.index("mhi_stream_feed_eof_locked(mp)"))
        self.assertIn("if(accepted) mhi_wake_feeder(mp);", eof_body)
        self.assertIn("if(mhi_size == 0)", body)
        self.assertIn("return mhi_stream_eof(mp);", body)
        self.assertIn("!mhi_buffer", body)
        self.assertLess(body.index("if(mhi_size == 0)"),
                        body.index("!mhi_buffer"))
        self.assertLess(body.index("!mhi_buffer"),
                        body.index("AllocVec(sizeof(struct ListNode)"))

    def test_mhi_queue_exhaustion_requests_resumable_drain(self):
        source = self.read("mhi/mhizz9000.c")
        header = self.read("mhi/mhilib.h")
        self.assertIn("#define ZZ_MHI_DRAIN_IDLE_POLLS", source)
        self.assertIn("static BOOL mhi_stream_service_drain", source)
        drain = source[
            source.index("static BOOL mhi_stream_service_drain"):
            source.index("/* ********************* */\n/*  BEGIN feeder process */")
        ]
        self.assertIn("ZZ9K_AUDIO_STREAM_RESULT_NEED_INPUT", drain)
        self.assertIn("mhi_stream_feed_drain_locked(mp)", drain)
        self.assertIn("ZZ9K_AUDIO_STREAM_RESULT_DRAINED", drain)
        self.assertNotIn("mhi_stream_feed_eof_locked(mp)", drain)
        self.assertIn("mp->Status = MHIF_OUT_OF_DATA", drain)
        self.assertIn("mhi_signal_app(mp)", drain)
        feeder = source[
            source.index("static void mhi_feeder(void)"):
            source.index("/* ******************* */\n/*  END feeder process */")
        ]
        self.assertIn("drain_busy = mhi_stream_service_drain(mp);", feeder)
        self.assertIn("mp->play_pending || drain_busy", feeder)
        status = source[
            source.index("UBYTE i_MHIGetStatus"):
            source.index("void i_MHIPlay")
        ]
        self.assertIn("return mp->Status;", status)
        self.assertNotIn("ZZ9KAudioStream", status)
        self.assertIn("UBYTE eof_announced", header)
        self.assertIn("UBYTE drain_requested", header)
        self.assertIn("UBYTE starvation_polls", header)
        retry = source[
            source.index("static BOOL mhi_stream_status_retryable"):
            source.index("static BOOL mhi_stream_service_drain")
        ]
        self.assertIn("ZZ9K_STATUS_BUSY", retry)
        self.assertIn("ZZ9K_STATUS_TIMEOUT", retry)
        self.assertIn("mhi_stream_status_retryable(rc)", drain)
        self.assertIn("mp->Status = MHIF_STOPPED", drain)
        build = self.read("mhi/build.sh")
        self.assertIn("ZZ9K_LIBRARY_MIN_REVISION_AUDIO_STREAM_DRAIN", build)

    def test_mhi_feeder_does_not_use_vblank_timer(self):
        source = self.read("mhi/mhizz9000.c")
        feeder = source[
            source.index("static void mhi_feeder(void)"):
            source.index("/* ******************* */\n/*  END feeder process */")
        ]
        self.assertIn('OpenDevice((STRPTR)"timer.device", UNIT_MICROHZ,',
                      feeder)
        self.assertNotIn("UNIT_VBLANK", feeder)

    def test_mhi_buffer_completion_tracks_decoder_consumption(self):
        source = self.read("mhi/mhizz9000.c")
        header = self.read("mhi/mhilib.h")
        self.assertIn("ULONG submitted_bytes", header)
        self.assertRegex(header, r"ULONG\s+StreamEnd")
        self.assertRegex(header, r"UBYTE\s+StreamEndValid")
        self.assertNotIn("HoldUntilDrain", header)
        complete = source[
            source.index("static void mhi_complete_consumed"):
            source.index("static void mhi_feed_pending")
        ]
        self.assertIn("node->StreamEnd", complete)
        self.assertIn("node->StreamEndValid", complete)
        self.assertNotIn("node->StreamEnd == 0", complete)
        self.assertIn("mp->result.bytes_consumed", complete)
        self.assertIn("node->Played = TRUE", complete)
        self.assertIn("mhi_signal_app(mp)", complete)
        feed = source[
            source.index("static void mhi_feed_pending"):
            source.index("static BOOL mhi_stream_open")
        ]
        self.assertIn("it->Index < it->Size", feed)
        self.assertIn("mp->submitted_bytes += chunk", feed)
        self.assertIn("node->StreamEnd = mp->submitted_bytes", feed)
        self.assertIn("node->StreamEndValid = TRUE", feed)
        self.assertIn("mp->drain_requested = FALSE", feed)
        self.assertIn("mhi_complete_consumed(mp", feed)
        self.assertNotIn("Fully handed to the card: the app may reclaim it", feed)
        get_empty = source[
            source.index("APTR i_MHIGetEmpty"):
            source.index("UBYTE i_MHIGetStatus")
        ]
        self.assertNotIn("wake_eof", get_empty)
        self.assertNotIn("mhi_signal_app(mp);", get_empty)
        queue = source[
            source.index("BOOL i_MHIQueueBuffer"):
            source.index("APTR i_MHIGetEmpty")
        ]
        self.assertIn("BufferNode->StreamEndValid = FALSE", queue)

    def test_mhi_get_empty_returns_one_buffer_per_call(self):
        source = self.read("mhi/mhizz9000.c")
        body = source[
            source.index("APTR i_MHIGetEmpty"):
            source.index("UBYTE i_MHIGetStatus")
        ]
        self.assertNotIn("for(;;)", body)
        self.assertIn("BufferNode->Played != FALSE", body)
        self.assertIn("mhi_buffer = BufferNode->Buffer;", body)
        self.assertIn("RemHead((struct List *)mp->BufferList);", body)

    def test_ahi_frequency_attr_rejects_bad_indices(self):
        source = self.read("ahi/driver/zz9000ax-ahi.c")
        body = source[
            source.index("case AHIDB_Frequency:"):
            source.index("case AHIDB_Index:")
        ]
        self.assertIn("arg < 0", body)
        self.assertIn("arg >= ZZ_NUM_FREQS", body)
        self.assertLess(body.index("arg < 0"), body.index("freqs[arg]"))

    def test_ahi_stop_start_silences_and_resets_ring(self):
        header = self.read("ahi/driver/zz9000ax-ahi.h")
        source = self.read("ahi/driver/zz9000ax-ahi.c")
        stop_body = source[
            source.index("intAHIsub_Stop"):
            source.index("static uint32_t __attribute__((used)) intAHIsub_Start")
        ]
        start_body = source[
            source.index("intAHIsub_Start"):
            source.index("static int32_t __attribute__((used)) intAHIsub_GetAttr")
        ]

        self.assertIn("uint32_t buf_offset;", header)
        self.assertIn("static void zero_hw_audio_ring", source)
        self.assertIn("ahi_data->play_stop = 1;", stop_body)
        self.assertIn("ahi_data->record_stop = 1;", stop_body)
        self.assertIn("update_hw_interrupts(ahi_data);", stop_body)
        self.assertIn("ahi_data->buf_offset = 0;", stop_body)
        self.assertIn("zero_hw_audio_ring(ahi_data);", stop_body)
        self.assertIn("ahi_data->buf_offset = 0;", start_body)
        self.assertIn("zero_hw_audio_ring(ahi_data);", start_body)
        self.assertIn("ahi_data->record_sequence =", start_body)
        self.assertIn("ahi_data->record_stop = 0;", start_body)
        self.assertIn("update_hw_interrupts(ahi_data);", start_body)

    def test_ahi_recording_protocol_and_callback_contract(self):
        shared = self.read("include/zz9000_ax.h")
        header = self.read("ahi/driver/zz9000ax-ahi.h")
        source = self.read("ahi/driver/zz9000ax-ahi.c")

        for token in (
            "ZZ_AX_AUDIO_CONFIG_RECORD",
            "ZZ_AX_AUDIO_CONFIG_TX_STATUS_CAPABLE",
            "ZZ_AX_AUDIO_RX_STATUS_CAPABLE",
            "ZZ_AX_AUDIO_RX_STATUS_PERIOD_MASK",
            "ZZ_AX_AUDIO_RX_STATUS_SEQUENCE_MASK",
            "ZZ_AX_AUDIO_TX_STATUS_CAPABLE",
            "ZZ_AX_AUDIO_TX_STATUS_PERIOD_MASK",
            "ZZ_AX_AUDIO_TX_STATUS_SEQUENCE_MASK",
            "ZZ_AX_RX_BUFFER_DELTA",
        ):
            self.assertIn(token, shared)

        self.assertIn("ZZ_REG_AUDIO_TX_STATUS",
                      self.read("include/zz9000_hw.h"))

        self.assertIn("recording_supported", source)
        self.assertIn("playback_period_ready", source)
        self.assertIn("sequence == ahi_data->play_sequence", source)
        self.assertIn("zz_ax_audio_tx_status_sequence(status)", source)
        self.assertIn("zz_ax_audio_tx_status_period(status)", source)
        self.assertIn("period_offset + ZZ_AX_BYTES_PER_PERIOD", source)
        self.assertIn("uint8_t tx_status_capable;", header)
        self.assertIn("ahi_data->tx_status_capable", source)
        self.assertIn("AHISF_CANRECORD", source)
        self.assertIn("AHIDB_Record", source)
        self.assertIn("AHIDB_FullDuplex", source)
        self.assertIn("AHIDB_MaxRecordSamples", source)
        self.assertIn("AHISF_RECORD", source)
        self.assertIn("AHIST_S16S", source)
        self.assertIn("ahiac_SamplerFunc", source)
        self.assertIn("struct AHIRecordMessage record_message;",
                      header)
        self.assertIn("uint16_t play_sequence;",
                      header)


    def test_ahi_revoked_fabric_lease_recovers_with_backoff(self):
        """Active playback reacquires a revoked lease from worker context."""
        header = self.read("ahi/driver/zz9000ax-ahi.h")
        source = self.read("ahi/driver/zz9000ax-ahi.c")
        pump_start = source.index("static void fabric_lease_pump")
        pump = source[
            pump_start:
            source.index("static void fabric_timer_post", pump_start)
        ]

        self.assertIn("struct timeval lease_retry_deadline;", header)
        recovery = pump.index(
            "if (!ahi_data->lease_held || !session->mapped)"
        )
        reacquire = pump.index("fabric_lease_acquire(", recovery)
        credits = pump.index("zz9k_audio_ring_take_credits", reacquire)
        self.assertLess(recovery, reacquire)
        self.assertLess(reacquire, credits)
        self.assertIn(
            "if (ahi_data->play_stop || ahi_data->lease_held)", pump
        )
        self.assertIn("GetSysTime(&now);", pump)
        self.assertIn(
            "now.tv_secs < ahi_data->lease_retry_deadline.tv_secs", pump
        )
        self.assertIn(
            "GetSysTime(&ahi_data->lease_retry_deadline);", pump
        )
        self.assertIn(
            "lease_retry_deadline.tv_secs += LEASE_RETRY_SECONDS", pump
        )
        revoked = pump.index("ZZ9K_AUDIO_RING_CREDIT_REVOKED", credits)
        revoked_body = pump[revoked:]
        self.assertIn("ahi_data->lease_held = 0;", revoked_body)
        self.assertIn(
            "ahi_data->lease_retry_deadline.tv_secs = 0;", revoked_body
        )
        self.assertIn("memset(session, 0, sizeof(*session));", revoked_body)

    def test_ahi_fabric_worker_requires_pacing_timer(self):
        """Fabric allocation must fail unless the worker can pace leases."""
        source = self.read("ahi/driver/zz9000ax-ahi.c")
        worker = source[
            source.index("void WorkerProcess()"):
            source.index("// TW: C interrupt service routine")
        ]
        timer_setup = worker.index("ahi_data->lease_timer_port = CreateMsgPort()")
        fatal_gate = worker.index(
            "if (ahi_data->fabric_mode && !lease_timer_sig)"
        )
        failure_return = worker.index("return;", fatal_gate)
        success_handshake = worker.index(
            "Signal(ahi_data->t_mainproc", failure_return
        )
        self.assertLess(timer_setup, fatal_gate)
        self.assertLess(worker.index("fabric_timer_post(ahi_data)"),
                        success_handshake)
        setup = worker[timer_setup:fatal_gate]
        self.assertIn("DeleteIORequest", setup)
        self.assertIn("DeleteMsgPort", setup)
        failure = worker[fatal_gate:success_handshake]
        # worker_exit_signal() clears worker_process and signals the parent
        # under Forbid; timer_pair_test checks that behaviour on this path.
        self.assertIn("worker_exit_signal(ahi_data);", failure)
        self.assertIn("return;", failure)

    def test_ahi_exclusive_owner_is_claimed_before_hardware_mutation(self):
        header = self.read("ahi/driver/zz9000ax-ahi.h")
        mhi_header = self.read("mhi/mhilib.h")
        shared = self.read("include/zz9000_ax.h")
        source = self.read("ahi/driver/zz9000ax-ahi.c")
        mhi_source = self.read("mhi/mhizz9000.c")
        ahi_asm = self.read("ahi/driver/asmfuncs.s")
        mhi_asm = self.read("mhi/asmfuncs.s")
        alloc_body = source[
            source.index("intAHIsub_AllocAudio"):
            source.index("static void __attribute__((used)) intAHIsub_FreeAudio")
        ]
        free_body = source[
            source.index("intAHIsub_FreeAudio"):
            source.index("intAHIsub_Stop")
        ]
        destroy_body = source[
            source.index("void destroy_interrupt"):
            source.index("#define Z9AX_MHI_MODE_NONE")
        ]

        self.assertIn("struct z9ax *owner;", header)
        self.assertIn("ZZ_AX_IRQ_NAME_MHI_FABRIC", shared)
        self.assertIn("Z9AXBase->owner = NULL;", source)
        self.assertIn("mhi_mode = mhi_mode_locked();", alloc_body)
        owner_condition = (
            "(mhi_mode != Z9AX_MHI_MODE_NONE &&\n"
            "       (!ahi_data->fabric_mode || "
            "mhi_mode != Z9AX_MHI_MODE_FABRIC))"
        )
        self.assertIn(owner_condition, alloc_body)
        self.assertIn("Z9AXBase->owner = ahi_data;", alloc_body)
        forbid = alloc_body.index("Forbid();")
        owner_check = alloc_body.index(owner_condition)
        owner_publish = alloc_body.index("Z9AXBase->owner = ahi_data;")
        irq_install = alloc_body.index(
            "install_irq_server_locked(ahi_data);", owner_publish
        )
        success_permit = alloc_body.index("Permit();", irq_install)
        self.assertLess(forbid, owner_check)
        self.assertLess(owner_check, owner_publish)
        self.assertLess(owner_publish, irq_install)
        self.assertLess(irq_install, success_permit)
        self.assertLess(
            owner_check,
            alloc_body.index("write_reg(hw_addr, ZZ_REG_AUDIO_CONFIG, 0)")
        )
        self.assertLess(
            owner_check,
            alloc_body.index("zero_hw_audio_ring(ahi_data)")
        )
        self.assertIn("Z9AXBase->owner = NULL;", destroy_body)
        self.assertLess(
            free_body.index("disable_hw_interrupt(ahi_data);"),
            free_body.index("destroy_interrupt(ahi_data);")
        )

        ahi_prepare = source[
            source.index("static void prepare_irq_struct"):
            source.index("static void install_irq_server_locked")
        ]
        ahi_install = source[
            source.index("static void install_irq_server_locked"):
            source.index("static uint16_t active_hw_interrupts")
        ]
        self.assertIn(
            "irq->is_Node.ln_Name = ZZ_AX_IRQ_NAME_AHI;", ahi_prepare
        )
        self.assertIn(
            "fabric->is_Node.ln_Name = ZZ_AX_IRQ_NAME_AHI_FABRIC;",
            ahi_prepare
        )
        self.assertIn("fabric->is_Code = (void*)dev_token_isr;", ahi_prepare)
        self.assertIn("AddIntServer(INTB_PORTS, fabric);", ahi_install)
        self.assertIn("RemIntServer(INTB_PORTS, fabric);", destroy_body)
        self.assertIn("struct Interrupt irq_fabric_token;", header)
        self.assertIn("_dev_token_isr:", ahi_asm)

        prepare = mhi_source[
            mhi_source.index("static void prepare_irq_structs"):
            mhi_source.index("static void install_irq_server_locked")
        ]
        self.assertIn(
            "mp->irq.is_Node.ln_Name = ZZ_AX_IRQ_NAME_MHI;", prepare
        )
        self.assertIn(
            "mp->irq_fabric_token.is_Node.ln_Name = "
            "ZZ_AX_IRQ_NAME_MHI_FABRIC;", prepare
        )
        self.assertIn(
            "mp->irq_fabric_token.is_Code = (void*)dev_token_isr;", prepare
        )
        caps_gate = mhi_source.index("const ULONG required_caps")
        legacy_reject = mhi_source.index(
            "if(ahi_mode == MHI_AHI_MODE_LEGACY)", caps_gate
        )
        promote = mhi_source.index(
            "AddIntServer(INTB_PORTS, &mp->irq_fabric_token)",
            legacy_reject
        )
        promote_window = mhi_source[legacy_reject:promote + 250]
        self.assertIn("Forbid();", promote_window)
        self.assertIn("mp->fabric_token_installed = TRUE;", promote_window)
        self.assertIn("Permit();", promote_window)
        self.assertLess(caps_gate, legacy_reject)
        self.assertLess(legacy_reject, promote)
        self.assertIn("struct Interrupt irq_fabric_token;", mhi_header)
        self.assertIn("_dev_token_isr:", mhi_asm)
        self.assertIn(
            "RemIntServer(INTB_PORTS, &mp->irq_fabric_token)", mhi_source
        )

    def test_ahi_duplex_tool_uses_one_control_for_both_directions(self):
        source = self.read("ahi/duplextest/ZZAXDuplexTest.c")
        start_body = source[
            source.index("struct TagItem start_tags[]"):
            source.index("control_result = AHI_ControlAudioA")
        ]
        hook_body = source[
            source.index("static ULONG record_hook"):
            source.index("static void put_le16")
        ]

        self.assertEqual(1, source.count("audioctrl = AHI_AllocAudioA("))
        self.assertIn(
            "{ AHIC_Play, paula_cross_mode ? FALSE : TRUE }", start_body
        )
        self.assertNotIn("capture_only", source)
        self.assertIn("{ AHIC_Record, TRUE }", start_body)
        self.assertIn("{ AHIA_RecordFunc, (ULONG)&hook }", source)
        self.assertIn("message->ahirm_Type != AHIST_S16S", hook_body)
        self.assertLess(
            hook_body.index(
                "if (context->frames >= context->capacity_frames)"
            ),
            hook_body.index("message->ahirm_Type != AHIST_S16S")
        )
        self.assertIn("if (frames > remaining) {\n    frames = remaining;", hook_body)
        self.assertNotIn("overflow_frames", source)
        self.assertNotIn("Write(", hook_body)
        self.assertIn("if (!Close(file))", source)
        self.assertIn("DeleteFile((CONST_STRPTR)path);", source)
        self.assertIn(
            "static UBYTE paula_channel[] = { PAULA_LEFT_MASK };", source
        )
        self.assertIn(
            "paula_io->ioa_Request.io_Flags = ADIOF_NOWAIT;", source
        )
        self.assertIn("ADIOF_PERVOL | ADIOF_WRITEMESSAGE;", source)
        self.assertIn("AllocVec(sizeof(paula_sine), MEMF_CHIP)", source)
        self.assertIn("GetMsg(paula_port) != &paula_io->ioa_WriteMsg", source)
        self.assertIn("paula_start=PASS channel=left", source)
        self.assertIn("paula_io->ioa_Period = PAULA_PERIOD;", source)
        self.assertIn("paula_io->ioa_Cycles = 0;", source)
        self.assertIn("AbortIO((struct IORequest *)paula_io);", source)

    def test_ahi_recording_drains_only_resident_periods(self):
        source = self.read("ahi/driver/zz9000ax-ahi.c")
        body = source[
            source.index("static void process_recording"):
            source.index("void WorkerProcess")
        ]

        self.assertIn("zz_ax_audio_rx_sequence_distance", body)
        self.assertIn("available > ZZ_AX_AUDIO_RX_RESIDENT_PERIODS", body)
        self.assertIn("available = ZZ_AX_AUDIO_RX_RESIDENT_PERIODS", body)
        self.assertIn("newest_period + ZZ_AX_AUDIO_PERIODS", body)
        self.assertIn("period * ZZ_AX_BYTES_PER_PERIOD", body)

    def test_build_all_runs_the_sdk_build_on_the_host(self):
        """sdk/build.sh drives the SDK's own Docker build, which compiles
        and packages aar-run, so build-all must invoke it on the host: the
        amiga-docker.sh wrapper mounts only this repo. A Docker-first
        invocation never writes the host marker. build-all builds no
        launcher of its own."""
        import stat

        self.assertNotIn("ZZRun", self.read("tools/build-all.sh"))
        stub = "#!/bin/sh\nexit 0\n"
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            tools = root / "tools"
            tools.mkdir()
            (tools / "build-all.sh").write_bytes(
                (ROOT / "tools" / "build-all.sh").read_bytes()
            )
            (tools / "amiga-docker.sh").write_text(
                "#!/bin/sh\nprintf '%s\\n' \"$*\" >> docker-invocations\nexit 0\n",
                encoding="utf-8",
                newline="\n",
            )
            (tools / "check-release.sh").write_text(
                stub, encoding="utf-8", newline="\n"
            )
            for rel in (
                "ZZTop/build-gcc.sh",
                "mhi/build.sh",
                "ahi/driver/build.sh",
            ):
                path = root / rel
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(stub, encoding="utf-8", newline="\n")
            (root / "sdk").mkdir()
            (root / "sdk" / "build.sh").write_text(
                "#!/bin/sh\nset -eu\n"
                "printf 'host sdk=%s\\n' \"${ZZ9000_SDK:-}\" "
                "> sdk-host-marker\n"
                "test -n \"${ZZ9000_SDK:-}\"\n",
                encoding="utf-8",
                newline="\n",
            )
            (root / "rtg" / "tests").mkdir(parents=True)
            (root / "rtg" / "tests" / "Makefile").write_text(
                "test:\n\t@echo ok\n", encoding="utf-8", newline="\n"
            )
            bindir = root / "bin"
            bindir.mkdir()
            (bindir / "make").write_text(stub, encoding="utf-8", newline="\n")
            for path in root.rglob("*"):
                if path.is_file():
                    path.chmod(path.stat().st_mode | stat.S_IEXEC)

            env = os.environ.copy()
            env["ZZ9000_SDK"] = "sdk-tree"
            env["PATH"] = str(bindir) + os.pathsep + env.get("PATH", "")
            result = subprocess.run(
                ["sh", str(tools / "build-all.sh")],
                cwd=root,
                env=env,
                text=True,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                check=False,
                timeout=60,
            )
            docker_log = ""
            docker_path = root / "docker-invocations"
            if docker_path.is_file():
                docker_log = docker_path.read_text(encoding="utf-8")
            marker = root / "sdk-host-marker"
            self.assertTrue(
                marker.is_file(),
                "sdk/build.sh was not run on the host\n%s\ndocker:\n%s"
                % (result.stdout, docker_log),
            )
            self.assertIn("sdk=sdk-tree", marker.read_text(encoding="utf-8"))
            self.assertEqual(0, result.returncode, result.stdout)
            for line in docker_log.splitlines():
                self.assertFalse(
                    line.startswith("sdk"),
                    "build-all invoked the SDK build inside amiga-docker.sh: %s"
                    % line,
                )

    def test_installer_icon_tooltypes_use_classic_format(self):
        """icon.library writes ToolTypes as a size longword plus
        length-prefixed strings. The installer drawer icon carries its
        ToolTypes that way."""
        installer = (
            ROOT / "installer" / "ZZ9000Installer" / "Install ZZ9000.info"
        ).read_bytes()
        self.assertEqual(
            ["APPNAME=ZZ9000", "MINUSER=AVERAGE"],
            read_classic_tooltypes(installer, allow_trailing=True),
        )

    AAR_RUN_PAYLOADS = ("C/aar-run", "C/aar-run.info", "Docs/aar-run.guide")

    def _fake_sdk_package(self, sdk):
        """The packaged SDK tree sdk/build.sh collects from: each file holds
        its own relative path."""
        pkg = sdk / "build" / "package" / "amigaos3"
        rels = [
            "Libs/zz9k.library",
            "Libs/aar.library",
            "Libs/mpega.library",
            "Classes/DataTypes/zz9k-picture.datatype",
            "Classes/DataTypes/zz9k-sound.datatype",
            "Storage/DataTypes/ZZ9000-JPEG",
            "C/zz9k-info",
            "C/zz9k-services",
            "C/ZZView",
            "C/ZZView.info",
            "C/zz9k-mp3",
            "C/zz9k-cryptobench",
            "C/zz9k-archive",
            "C/zz9k-blockstore",
            "C/ZZPlay",
            "C/ZZPlay.info",
            "Docs/ZZPlay.guide",
            "Docs/ZZPlay-project.info",
            "Docs/zz9k-blockstore.guide",
            "Developer/libaarserve.a",
        ] + list(self.AAR_RUN_PAYLOADS)
        for rel in rels:
            path = pkg / rel
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(rel.encode("ascii"))
        return pkg

    def _run_sdk_build(self, base, drop=None):
        """Run a copy of sdk/build.sh against a fake packaged SDK tree, so
        the real sdk/out is never touched."""
        drivers = base / "drivers"
        (drivers / "sdk").mkdir(parents=True)
        for name in ("build.sh", "SDK_REF"):
            shutil.copy(ROOT / "sdk" / name, drivers / "sdk" / name)
        sdk = base / "firmware" / "sdk"
        pkg = self._fake_sdk_package(sdk)
        if drop:
            (pkg / drop).unlink()
        env = os.environ.copy()
        env["ZZ9000_SDK"] = str(sdk)
        env["SDK_SKIP_BUILD"] = "1"
        result = subprocess.run(
            ["sh", str(drivers / "sdk" / "build.sh")],
            cwd=drivers,
            env=env,
            text=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            check=False,
            timeout=60,
        )
        return result, drivers / "sdk" / "out"

    def test_sdk_build_collects_programs_with_icons_and_manuals(self):
        with tempfile.TemporaryDirectory() as tmp:
            result, out = self._run_sdk_build(pathlib.Path(tmp))
            self.assertEqual(0, result.returncode, result.stdout)
            for rel in (self.AAR_RUN_PAYLOADS + self.BLOCKSTORE_PAYLOADS
                        + self.VIEW_PAYLOADS):
                self.assertEqual(rel.encode("ascii"),
                                 (out / rel).read_bytes(), rel)
            # The static library is for developers and stays in the SDK
            # package; the installer drawer does not carry it.
            self.assertFalse((out / "Developer").exists())

    def test_sdk_build_refuses_incomplete_programs(self):
        for rel in self.AAR_RUN_PAYLOADS + self.VIEW_PAYLOADS:
            with self.subTest(missing=rel):
                with tempfile.TemporaryDirectory() as tmp:
                    result, _out = self._run_sdk_build(
                        pathlib.Path(tmp), drop=rel)
                    self.assertNotEqual(0, result.returncode, result.stdout)
                    self.assertIn(rel, result.stdout)


if __name__ == "__main__":
    unittest.main()
