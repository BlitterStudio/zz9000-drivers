/*
 * In-memory board transport for configuration save tests. The real FWUP
 * client stages commands here; only CLOSE publishes the saved file.
 *
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <string.h>
#include <exec/types.h>
#include "fwup_client.h"
#include "fwup_amiga.h"
#include "zz_crc32.h"

char fwup_test_saved_text[FWUP_CHUNK_BYTES];
uint16_t fwup_test_saved_len;
static uint8_t staging[FWUP_CHUNK_BYTES];
static char pending[FWUP_CHUNK_BYTES];
static uint16_t pending_len, chunk_len, status;
static int opened;
static uint32_t crc_value;
static int crc_armed;

static uint16_t read_status(struct fwup_io *io)
{ (void)io; return status; }

static uint8_t *buffer(struct fwup_io *io)
{ (void)io; return staging; }

static void write_len(struct fwup_io *io, uint16_t len)
{ (void)io; chunk_len = len; }

static void write_crc_hi(struct fwup_io *io, uint16_t hi)
{ (void)io; crc_value = (uint32_t)hi << 16; }

static void write_crc_lo(struct fwup_io *io, uint16_t lo)
{ (void)io; crc_value |= lo; crc_armed = 1; }

/* This board reports the CRC check and, unlike the firmware, refuses a
 * WRITE or CLOSE that arrives without one, so every save in the tests
 * proves that the caller asked for verification. */
static int crc_matches(const void *data, uint16_t len)
{
    int ok = crc_armed && crc_value == zz_crc32(0, data, len);

    crc_armed = 0;
    return ok;
}

static void write_cmd(struct fwup_io *io, uint16_t cmd)
{
    (void)io;
    status = FWUP_OK;
    if (cmd != FWUP_CMD_WRITE && cmd != FWUP_CMD_CLOSE)
        crc_armed = 0;
    switch (cmd) {
    case FWUP_CMD_OPEN:
        opened = 1;
        pending_len = 0;
        break;
    case FWUP_CMD_WRITE:
        if (!opened) { status = FWUP_ERR_STATE; break; }
        if (chunk_len == 0 || pending_len + chunk_len >= sizeof(pending)) {
            status = FWUP_ERR_LEN;
            break;
        }
        if (!crc_matches(staging, chunk_len)) {
            status = FWUP_ERR_CRC;
            break;
        }
        memcpy(pending + pending_len, staging, chunk_len);
        pending_len += chunk_len;
        break;
    case FWUP_CMD_CLOSE:
        if (!opened) { status = FWUP_ERR_STATE; break; }
        if (!crc_matches(pending, pending_len)) {
            status = FWUP_ERR_CRC;
            opened = 0;
            break;
        }
        memcpy(fwup_test_saved_text, pending, pending_len);
        fwup_test_saved_text[pending_len] = '\0';
        fwup_test_saved_len = pending_len;
        opened = 0;
        break;
    case FWUP_CMD_ABORT:
        opened = 0;
        break;
    default:
        status = FWUP_ERR_UNKNOWN;
        break;
    }
}

void fwup_io_init_board(struct fwup_io *io, ULONG board)
{
    (void)board;
    io->read_status = read_status;
    io->write_cmd = write_cmd;
    io->write_len = write_len;
    io->buffer = buffer;
    io->ctx = NULL;
    io->read_mirror = NULL;
    io->idle = NULL;
    io->write_crc_hi = write_crc_hi;
    io->write_crc_lo = write_crc_lo;
    io->verify_crc = 0;
    io->file_crc = 0;
}

int fwup_board_checks_crc(ULONG board)
{
    (void)board;
    return 1;
}
