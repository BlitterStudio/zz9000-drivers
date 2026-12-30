CC ?= cc
CFLAGS ?= -O2 -g -Wall -Wextra -Werror -std=c11

BUILD_DIR := build
TARGETS := $(BUILD_DIR)/mcast_test $(BUILD_DIR)/rx_test $(BUILD_DIR)/tx_test $(BUILD_DIR)/readers_test $(BUILD_DIR)/rxsum_test $(BUILD_DIR)/txmap_test

.PHONY: test clean

test: $(TARGETS)
	$(BUILD_DIR)/mcast_test
	$(BUILD_DIR)/rx_test
	$(BUILD_DIR)/tx_test
	$(BUILD_DIR)/readers_test
	$(BUILD_DIR)/rxsum_test
	$(BUILD_DIR)/txmap_test

$(BUILD_DIR)/mcast_test: mcast_test.c ../mcast.c ../mcast.h
	@mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) -I.. -o $@ mcast_test.c ../mcast.c

$(BUILD_DIR)/rx_test: rx_test.c ../rx.c ../rx.h ../ackprobe.h
	@mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) -I.. -o $@ rx_test.c ../rx.c

$(BUILD_DIR)/tx_test: tx_test.c ../tx.c ../tx.h
	@mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) -I.. -o $@ tx_test.c ../tx.c

$(BUILD_DIR)/readers_test: readers_test.c ../readers.h
	@mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) -I.. -o $@ readers_test.c

$(BUILD_DIR)/rxsum_test: rxsum_test.c ../rxsum.h
	@mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) -I.. -o $@ rxsum_test.c

$(BUILD_DIR)/txmap_test: txmap_test.c ../txmap.c ../txmap.h ../tx.h
	@mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) -I.. -o $@ txmap_test.c ../txmap.c

clean:
	rm -rf $(BUILD_DIR)
