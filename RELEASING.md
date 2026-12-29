# Releasing the ZZ9000 stack

A ZZ9000 release publishes firmware ZIPs from
[`zz9000-firmware`](https://github.com/BlitterStudio/zz9000-firmware) and an
installer LHA from
[`zz9000-drivers`](https://github.com/BlitterStudio/zz9000-drivers). Build
the matched pair before creating either tag. Publish the stable drivers
installer before making the stable firmware available to ZZTop.

| Repository | Published artifact |
| --- | --- |
| `zz9000-firmware` | One ZIP per `BOOT.bin` variant, with the codec modules. The firmware and `sdk/` sources are in the tagged tree. |
| `zz9000-drivers` | An installer LHA containing the drivers, SDK runtime payloads, and accelerated `amissl.library` builds. |

## Prerequisites

- Commit and tag signing are required in both repositories
  (`commit.gpgsign=true`, `tag.gpgsign=true`). Each `git commit` and `git tag`
  prompts for the GPG passphrase. For non-interactive tooling, unlock the
  agent first (for example `echo test | gpg --clearsign`); a non-interactive
  shell can't answer the pinentry prompt, so signing times out.
- Install and authenticate the `gh` CLI for release verification.

## Procedure

1. Choose the version and prepare the firmware.

   Use `vX.Y.Z-rcN` for a release candidate and `vX.Y.Z` for stable. Set
   `REVISION_MAJOR`, `REVISION_MINOR`, and `REVISION_PATCH` in the firmware's
   `ZZ9000_proto.sdk/ZZ9000OS/src/main.c`. All candidates for one release
   report the same numeric version. Record the commit and archive hashes
   to tell them apart. Freeze the firmware commit after CI passes.

2. Pin the installer to that firmware commit before tagging.

   Put the full 40-character firmware commit ID on the only line of
   `sdk/SDK_REF`. The commit must be reachable in the firmware repository.
   Update the versions of changed driver binaries and document compatibility
   changes. If the release changes the Zorro II aperture layout, tell users
   to install the firmware, bitstream, `ZZ9000.card`, SDK payloads, and
   accelerated AmiSSL together.

   For an RC, add the first 12 hex digits of `sdk/SDK_REF` and the matching
   `vX.Y.Z-rcN` tag to `candidates` in `common/fw_identity.h`. Keep the older
   entries so ZZTop can identify an earlier RC still running on the card.
   The release check compares the new entry with the pin on RC tag builds.

3. Build and verify the matching drivers commit in CI.

   The `sdk` and `amissl` jobs build from `sdk/SDK_REF`. The installer job
   uses that same commit to generate the AmigaGuide manuals. The AmiSSL build
   caches on the inputs it reads, so a tag run can reuse libraries built
   on a branch when those inputs are unchanged.

   `sdk/build.sh` and `amissl/build.sh` select an SDK tree in this order:
   `ZZ9000_SDK`, a sibling `../zz9000-firmware/sdk` checkout, then a clone at
   `sdk/work/zz9000-firmware` checked out at `SDK_REF`. The build uses the
   override and the sibling checkout as they are, so for a local release
   build, check out the commit recorded in `sdk/SDK_REF` there first.

4. Build a local installer only when it is needed for inspection.

   ```sh
   make build-all
   amissl/build.sh
   tools/check-release.sh
   tools/package-local.sh vX.Y.Z
   ```

   `make build-all` builds the driver components and SDK payloads. It does not
   build AmiSSL. `amissl/build.sh` produces the required AmiSSL 5.27 and 6.2
   libraries for `68020-40` and `68060`, while `tools/package-local.sh`
   stages them only when present. The package command creates
   `zz9000-drivers-vX.Y.Z.lha` after its release check passes.

5. Tag the matched pair after approval.

   Set `TAG` to the approved tag, and `FIRMWARE_COMMIT` and `DRIVERS_COMMIT`
   to the exact commits that passed CI. Push the firmware tag first.

   ```sh
   git -C ../zz9000-firmware tag -a "$TAG" "$FIRMWARE_COMMIT" -m "$TAG"
   git -C ../zz9000-firmware push origin "refs/tags/$TAG"
   git tag -a "$TAG" "$DRIVERS_COMMIT" -m "$TAG"
   git push origin "refs/tags/$TAG"
   ```

   The firmware workflow requires the complete set of variant ZIPs. The
   drivers workflow assembles and attaches the installer LHA. A tag with a
   suffix publishes as a prerelease; a stable tag creates a draft.

6. Verify both releases.

   ```sh
   gh release view "$TAG" -R BlitterStudio/zz9000-firmware
   gh release view "$TAG" -R BlitterStudio/zz9000-drivers
   ```

   Inspect the drivers LHA. It must include the SDK runtime payloads and
   `amissl_v362.library` plus `amissl_v41x.library` in both
   `Libs/AmiSSL/68020-40/` and `Libs/AmiSSL/68060/`. The SDK runtime payloads
   include `Libs/aar.library`, `Tools/aar-run`, `Tools/aar-run.info`,
   `Docs/aar-run.guide`, `Tools/zz9k-blockstore` and
   `Docs/zz9k-blockstore.guide`; `tools/check-release.sh` requires their
   sources (`sdk/out/Libs/aar.library`, `sdk/out/C/aar-run`,
   `sdk/out/C/aar-run.info`, `sdk/out/Docs/aar-run.guide`,
   `sdk/out/C/zz9k-blockstore` and `sdk/out/Docs/zz9k-blockstore.guide`).

   Confirm that the RC has not displaced the current stable release in
   GitHub Latest. For stable, stage the qualified RC payloads in the two
   drafts and verify the downloads before publishing. Publish the drivers
   first, then the firmware as Latest so ZZTop can offer the update.

## Tag and packaging rules

Both workflows run for branch pushes, pull requests, manual dispatches, and
`v*` tag pushes. Only a tag push creates a GitHub release. The workflows do
not check matching tag names; use the same tag in both repositories.
A retry refuses to create a second release for an existing tag, including a
draft. If creation stopped after leaving an incomplete draft, review that
draft before deciding whether to finish it or delete it and retry.
Never replace the files under a published candidate tag. If a candidate
needs a fix, build and qualify a new matched pair under the next RC tag.

`tools/check-release.sh` checks the complete local installer input set. It
also rejects `sd-boot/zzsd.device` at 7,424 bytes or larger; the maximum size
is 7,423 bytes.

## Submit to Aminet

After step 6, use the firmware repository's
[Aminet staging command](https://github.com/BlitterStudio/zz9000-firmware/blob/master/BUILD.md#stage-the-aminet-packages).
GitHub remains the source of the release binaries; its workflows do not
upload to Aminet.

1. Run `lha t zz9000-firmware.lha` and `lha t zz9000-drivers.lha` in the
   staging directory. Check that the firmware archive has one drawer under
   `zz9000-firmware/` for every variant in the tagged firmware README.
2. Read both `.readme` files. Check the release version, uploader address,
   and access to the matching sources without signing in. Check that the
   overviews describe what the packages provide and name any hardware
   requirements. Check that the highlights match the final release notes
   and name concrete changes without promotional wording. Check the drivers'
   `sdk/SDK_REF`, the source pins and build recipes it references (including
   AAR and AmiSSL).
   The [Aminet upload rules](https://wiki.aminet.net/Uploading_instructions)
   require sources or a written offer for GNU software. Keep the tagged
   release notes linked from each readme available for upgrades.
3. Use binary transfer mode and anonymous FTP to upload the four files
   individually to `ftp://main.aminet.net/new/`. Use the uploader email as
   the FTP password. The `Type: driver/video` header selects the destination;
   do not upload the directory or change the filenames between releases.
4. After Aminet processes the uploads, check `driver/video/zz9000-firmware`
   and `driver/video/zz9000-drivers` for the expected version and download.
