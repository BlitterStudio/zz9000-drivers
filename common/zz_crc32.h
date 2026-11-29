/*
 * CRC-32/ISO-HDLC, the checksum zlib's crc32() computes: reflected
 * polynomial 0xEDB88320, initial value and final XOR 0xFFFFFFFF.
 * Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * 32-bit table lookup with no 64-bit arithmetic, for a 68020. The firmware
 * checks FWUP transfers with the same function (see fwup_client.h).
 */
#ifndef ZZ_CRC32_H
#define ZZ_CRC32_H

#include <stddef.h>
#include <stdint.h>

/* Extend the CRC of earlier data with len more bytes. Start from 0:
 * zz_crc32(0, "123456789", 9) == 0xCBF43926, and splitting the input over
 * several calls gives the same result as one call over all of it. */
uint32_t zz_crc32(uint32_t crc, const void *data, size_t len);

#endif /* ZZ_CRC32_H */
