# Empty means tools/amiga-docker.sh's pinned GCC 16 image.
AMIGA_IMAGE ?=
AMIGA_DOCKER = ./tools/amiga-docker.sh

.PHONY: all build-all package-local check-release quality rtg-tests zzpattern mhi-tests \
	net-tests ahi-voice-tests ahi-lifecycle-test rtg zztop zzscanlines zzgamma zzdebugout zzfwupdate \
	usb-poseidon sd-boot net ZZNetStats mhi ahi ahi-duplextest ahi-voicetest ZZDiag ZZCapture sdk \
	amissl whdload-audio whdload-audio-tests

all: build-all

build-all:
	AMIGA_IMAGE="$(AMIGA_IMAGE)" ./tools/build-all.sh

package-local:
	./tools/package-local.sh

check-release:
	./tools/check-release.sh

quality:
	./tools/check-quality.sh

rtg-tests:
	$(MAKE) -C rtg/tests test

zzpattern:
	# Keep the shared test build directory writable by the host user.
	@mkdir -p rtg/tests/build/zzpattern
	AMIGA_IMAGE="$(AMIGA_IMAGE)" $(AMIGA_DOCKER) rtg/tests make zzpattern

net-tests:
	$(MAKE) -C net/tests test

# The MHI transport geometry, and the stream buffer lifecycle against a model
# of the firmware (needs the staged zz9k.library client headers).
mhi-tests:
	./tools/stage-zz9k-headers.sh mhi/zz9k-headers .
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror \
		-o mhi/transport_geometry_test mhi/transport_geometry_test.c
	./mhi/transport_geometry_test
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror -Imhi -Imhi/zz9k-headers \
		-o mhi/stream_rings_test mhi/stream_rings_test.c mhi/stream_rings.c
	./mhi/stream_rings_test
	rm -f mhi/transport_geometry_test mhi/stream_rings_test

# The AHI hardware-mixing channel model, against the real voice engine.
ahi-voice-tests:
	./tools/ahi-voice-tests.sh

# The driver's library vectors, init() and AllocAudio under vamos, no card.
ahi-lifecycle-test:
	./tools/ahi-lifecycle-test.sh

# WHDLoad.Audio with the ZZ9000AX driver; fetches the winstalls plugin source.
whdload-audio:
	AMIGA_IMAGE="$(AMIGA_IMAGE)" ./whdload-audio/build.sh

# Host test of that driver under qemu-m68k.
whdload-audio-tests:
	AMIGA_IMAGE="$(AMIGA_IMAGE)" ./whdload-audio/tests/run-tests.sh

rtg:
	AMIGA_IMAGE="$(AMIGA_IMAGE)" $(AMIGA_DOCKER) rtg ./build.sh

zztop:
	AMIGA_IMAGE="$(AMIGA_IMAGE)" $(AMIGA_DOCKER) ZZTop ./build-gcc.sh

zzscanlines:
	AMIGA_IMAGE="$(AMIGA_IMAGE)" $(AMIGA_DOCKER) ZZScanlines \
		m68k-amigaos-gcc -O2 -noixemul -I../include \
		-o ZZScanlines ZZScanlines.c -lamiga

zzgamma:
	AMIGA_IMAGE="$(AMIGA_IMAGE)" $(AMIGA_DOCKER) ZZGamma \
		m68k-amigaos-gcc -O2 -noixemul -I../include \
		-o ZZGamma ZZGamma.c -lamiga


zzdebugout:
	AMIGA_IMAGE="$(AMIGA_IMAGE)" $(AMIGA_DOCKER) ZZDebugOut \
		m68k-amigaos-gcc -O2 -noixemul -Wall -Wextra -Werror -I../include \
		-o ZZDebugOut ZZDebugOut.c -lamiga
zzfwupdate:
	AMIGA_IMAGE="$(AMIGA_IMAGE)" $(AMIGA_DOCKER) ZZFwUpdate \
		m68k-amigaos-gcc -O2 -noixemul -Wall -Wextra \
		-Wstack-usage=2048 -Werror -I../include -I../common \
		-o ZZFwUpdate ZZFwUpdate.c ../common/amiga_stack.c \
		../common/fwup_amiga.c ../common/fwup_client.c ../common/zz_crc32.c -lamiga

usb-poseidon:
	AMIGA_IMAGE="$(AMIGA_IMAGE)" $(AMIGA_DOCKER) usb-poseidon ./build.sh

sd-boot:
	AMIGA_IMAGE="$(AMIGA_IMAGE)" $(AMIGA_DOCKER) sd-boot ./build.sh

net:
	AMIGA_IMAGE="$(AMIGA_IMAGE)" $(AMIGA_DOCKER) net make

ZZNetStats:
	AMIGA_IMAGE="$(AMIGA_IMAGE)" $(AMIGA_DOCKER) net/ZZNetStats \
		m68k-amigaos-gcc -O2 -noixemul -Wall -Wextra \
		-Wno-unused-parameter -I../../include \
		-o ZZNetStats ZZNetStats.c -lamiga

# mhi/build.sh stages zz9k headers from the sibling zz9000-sdk checkout on
# the host, then re-execs itself through amiga-docker.sh.
mhi:
	AMIGA_IMAGE="$(AMIGA_IMAGE)" mhi/build.sh

ahi:
	AMIGA_IMAGE="$(AMIGA_IMAGE)" $(AMIGA_DOCKER) ahi/driver ./build.sh

ahi-duplextest:
	AMIGA_IMAGE="$(AMIGA_IMAGE)" $(AMIGA_DOCKER) ahi/duplextest ./build.sh

ahi-voicetest:
	AMIGA_IMAGE="$(AMIGA_IMAGE)" $(AMIGA_DOCKER) ahi/voicetest ./build.sh

ZZCapture:
	AMIGA_IMAGE="$(AMIGA_IMAGE)" $(AMIGA_DOCKER) ZZCapture ./build.sh

ZZDiag:
	AMIGA_IMAGE="$(AMIGA_IMAGE)" $(AMIGA_DOCKER) ZZDiag ./build.sh

# Host-side: these drive their own container invocations.
sdk:
	sdk/build.sh

amissl:
	amissl/build.sh
