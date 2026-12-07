# Releasing the ZZ9000 stack

A ZZ9000 release publishes firmware ZIPs from
[`zz9000-firmware`](https://github.com/BlitterStudio/zz9000-firmware) and an
installer LHA from
[`zz9000-drivers`](https://github.com/BlitterStudio/zz9000-drivers). Release
the firmware first, pin that firmware in the drivers repository, then publish
the drivers installer with the same `vX.Y.Z` tag.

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

1. Choose the version and prepare both repositories.

   Use `vX.Y.Z` for a normal release. Update the firmware version in
   `ZZ9000_proto.sdk/ZZ9000OS/src/main.c` (`REVISION_MAJOR` and
   `REVISION_MINOR`) and update the version of every changed driver binary.
   Update release notes for any compatibility change. If the release changes
   the Zorro 2 aperture layout, tell users to install matching firmware and
   bitstream, `ZZ9000.card`, SDK payloads, and accelerated AmiSSL together.

2. Publish the firmware release.

   Merge the intended firmware changes, push the commit, and wait for its CI
   run to pass. Create and push the tag:

   ```sh
   git tag vX.Y.Z
   git push origin vX.Y.Z
   ```

   The firmware workflow builds release assets on every run. For a `v*` tag,
   it requires the complete asset set and publishes a GitHub release after its
   required jobs finish.

3. Pin the drivers repository to the tagged firmware commit.

   Resolve the commit that the firmware tag identifies, then place that
   40-character commit ID on the only line of `sdk/SDK_REF`:

   ```sh
   git -C ../zz9000-firmware rev-parse vX.Y.Z^{commit}
   ```

   Commit and push the `SDK_REF` change. Wait for the drivers CI run to pass
   before tagging the drivers repository. The `sdk` and `amissl` CI jobs build
   from this pin, and the installer job checks out the same commit to generate
   its AmiGuide manuals. The `amissl` job keys its cache on the firmware paths
   the build reads (`sdk/integration/amissl`, `sdk/amiga/provider`,
   `sdk/host`, `sdk/include`, `sdk/tools`) and on `amissl/Dockerfile` and
   `amissl/build.sh`. When none of them changed since the last release, both
   the master run and the tag run reuse the libraries instead of spending most
   of an hour rebuilding them.

   `sdk/build.sh` and `amissl/build.sh` select an SDK tree in this order:
   `ZZ9000_SDK`, a sibling `../zz9000-firmware/sdk` checkout, then a clone at
   `sdk/work/zz9000-firmware` checked out at `SDK_REF`. The override and
   sibling checkout are used as-is. When building a release locally, ensure
   either one is at the commit recorded in `sdk/SDK_REF`.

4. Build a local installer only when it is needed for inspection.

   ```sh
   make build-all
   amissl/build.sh
   tools/check-release.sh
   tools/package-local.sh vX.Y.Z
   ```

   `make build-all` builds the driver components and SDK payloads. It does not
   build AmiSSL. `amissl/build.sh` produces the required AmiSSL 5.27 and 6.1
   libraries for `68020-40` and `68060`, while `tools/package-local.sh`
   stages them only when present. The package command creates
   `zz9000-drivers-vX.Y.Z.lha` after its release check passes.

5. Publish the drivers installer.

   After the `SDK_REF` commit has passed CI, create the same tag in the drivers
   repository and push it:

   ```sh
   git tag vX.Y.Z
   git push origin vX.Y.Z
   ```

   The drivers workflow rebuilds its required artifacts for the tag. Its
   `release` job assembles an installer on all workflow runs, but creates a
   GitHub release only for a `refs/tags/v*` ref.

6. Verify both published releases.

   ```sh
   gh release view vX.Y.Z -R BlitterStudio/zz9000-firmware
   gh release view vX.Y.Z -R BlitterStudio/zz9000-drivers
   ```

   Inspect the drivers LHA. It must include the SDK runtime payloads and
   `amissl_v362.library` plus `amissl_v41x.library` in both
   `Libs/AmiSSL/68020-40/` and `Libs/AmiSSL/68060/`. The SDK runtime payloads
   include `Libs/aar.library`, `Tools/aar-run`, `Tools/aar-run.info` and
   `Docs/aar-run.guide`; `tools/check-release.sh` requires their sources
   (`sdk/out/Libs/aar.library`, `sdk/out/C/aar-run`, `sdk/out/C/aar-run.info`
   and `sdk/out/Docs/aar-run.guide`).

## Tag and packaging rules

Both workflows run for branch pushes, pull requests, manual dispatches, and
`v*` tag pushes. A tag beginning with `v` creates a GitHub release. A tag that
contains a hyphen is marked as a prerelease. The workflows do not enforce
matching firmware and drivers tag names, so keep that coordination in the
release procedure.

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
