CC ?= cc
CFLAGS ?= -O2 -g
BUILD_DIR ?= build

TARGET := $(BUILD_DIR)/register_cache_test
TARGETS := $(TARGET) $(BUILD_DIR)/p96_settings_test \
	$(BUILD_DIR)/offscreen_bitmap_test $(BUILD_DIR)/overlay_feature_test \
	$(BUILD_DIR)/memory_layout_test $(BUILD_DIR)/videocap_mode_test \
	$(BUILD_DIR)/mode_timing_test $(BUILD_DIR)/custom_modeline_test \
	$(BUILD_DIR)/vblank_irq_test $(BUILD_DIR)/beam_scroll_test \
	$(BUILD_DIR)/staging_test $(BUILD_DIR)/blitter_async_test \
	$(BUILD_DIR)/tooltypes_test $(BUILD_DIR)/sprite_visibility_test

.PHONY: test zzpattern clean

test: $(TARGETS)
	$(TARGET)
	$(BUILD_DIR)/p96_settings_test
	$(BUILD_DIR)/offscreen_bitmap_test
	$(BUILD_DIR)/overlay_feature_test
	$(BUILD_DIR)/memory_layout_test
	$(BUILD_DIR)/videocap_mode_test
	$(BUILD_DIR)/mode_timing_test
	$(BUILD_DIR)/custom_modeline_test
	$(BUILD_DIR)/vblank_irq_test
	$(BUILD_DIR)/beam_scroll_test
	$(BUILD_DIR)/staging_test
	$(BUILD_DIR)/blitter_async_test
	$(BUILD_DIR)/tooltypes_test
	$(BUILD_DIR)/sprite_visibility_test

$(TARGET): register_cache_test.c ../blitter_cache.h
	@mkdir -p $(BUILD_DIR)
	$(CC) -Wall -Wextra $(CFLAGS) -I.. -o $@ register_cache_test.c

$(BUILD_DIR)/p96_settings_test: p96_settings_test.c ../mode_timing.h
	@mkdir -p $(BUILD_DIR)
	$(CC) -Wall -Wextra $(CFLAGS) -I.. -o $@ p96_settings_test.c

$(BUILD_DIR)/offscreen_bitmap_test: offscreen_bitmap_test.c ../offscreen_bitmap.h
	@mkdir -p $(BUILD_DIR)
	$(CC) -Wall -Wextra $(CFLAGS) -I.. -o $@ offscreen_bitmap_test.c

$(BUILD_DIR)/overlay_feature_test: overlay_feature_test.c ../overlay_feature.h
	@mkdir -p $(BUILD_DIR)
	$(CC) -Wall -Wextra $(CFLAGS) -I.. -o $@ overlay_feature_test.c

$(BUILD_DIR)/memory_layout_test: memory_layout_test.c ../memory_layout.h
	@mkdir -p $(BUILD_DIR)
	$(CC) -Wall -Wextra $(CFLAGS) -I.. -o $@ memory_layout_test.c

$(BUILD_DIR)/videocap_mode_test: videocap_mode_test.c ../videocap_mode.h
	@mkdir -p $(BUILD_DIR)
	$(CC) -Wall -Wextra $(CFLAGS) -I../../common/tests/stubs -I.. \
		-I../../include -o $@ videocap_mode_test.c

$(BUILD_DIR)/mode_timing_test: mode_timing_test.c ../mode_timing.h
	@mkdir -p $(BUILD_DIR)
	$(CC) -Wall -Wextra $(CFLAGS) -I.. -o $@ mode_timing_test.c


$(BUILD_DIR)/custom_modeline_test: custom_modeline_test.c ../custom_modeline.h \
		../mode_timing.h ../../include/zz_custom_mode.h
	@mkdir -p $(BUILD_DIR)
	$(CC) -Wall -Wextra $(CFLAGS) -I.. -I../../include -o $@ custom_modeline_test.c

$(BUILD_DIR)/vblank_irq_test: vblank_irq_test.c ../vblank_irq.h
	@mkdir -p $(BUILD_DIR)
	$(CC) -Wall -Wextra $(CFLAGS) -I.. -o $@ vblank_irq_test.c

$(BUILD_DIR)/beam_scroll_test: beam_scroll_test.c ../beam_scroll.h ../mode_timing.h
	@mkdir -p $(BUILD_DIR)
	$(CC) -Wall -Wextra $(CFLAGS) -I.. -o $@ beam_scroll_test.c

$(BUILD_DIR)/blitter_async_test: blitter_async_test.c ../blitter_async.h \
		../blitter_batch.h ../tooltypes.h
	@mkdir -p $(BUILD_DIR)
	$(CC) -Wall -Wextra -std=c99 $(CFLAGS) -I.. -o $@ blitter_async_test.c

$(BUILD_DIR)/sprite_visibility_test: sprite_visibility_test.c ../sprite_visibility.h
	@mkdir -p $(BUILD_DIR)
	$(CC) -Wall -Wextra $(CFLAGS) -I.. -o $@ sprite_visibility_test.c

$(BUILD_DIR)/tooltypes_test: tooltypes_test.c ../tooltypes.h
	@mkdir -p $(BUILD_DIR)
	$(CC) -Wall -Wextra -std=c99 $(CFLAGS) -I.. -o $@ tooltypes_test.c

$(BUILD_DIR)/staging_test: staging_test.c ../staging.h
	@mkdir -p $(BUILD_DIR)
	$(CC) -Wall -Wextra $(CFLAGS) -I.. -o $@ staging_test.c

# Run on an Amiga, not as part of the host tests.
zzpattern:
	@mkdir -p $(BUILD_DIR)/zzpattern
	m68k-amigaos-gcc -O2 -m68020 -noixemul -Wall -o $(BUILD_DIR)/zzpattern/zzpattern zzpattern/zzpattern.c
	cp zzpattern/LICENSE $(BUILD_DIR)/zzpattern/

clean:
	rm -rf $(BUILD_DIR)
