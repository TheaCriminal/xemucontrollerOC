/*
 * QEMU Xbox EEPROM Generation (MCPX Version 1.0)
 *
 * Copyright (c) 2020 Mike Davis
 * Copyright (c) 2024 Ryan Wendland
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, see <http://www.gnu.org/licenses/>.
 */

#include "eeprom_generation.h"
#include "util/sha1.h"
#include "util/rc4.h"

static uint32_t xbox_eeprom_crc(uint8_t *data, size_t len) {
	uint32_t high = 0;
    uint32_t low = 0;
	for (int i = 0; i < len / 4; i++) {
		uint32_t val = le32_to_cpu(((uint32_t*)data)[i]);
		uint64_t sum = ((uint64_t)high << 32) | low;

		high = (sum + val) >> 32;
		low += val;
	}
	return ~(high + low);
}

static void xbox_sha1_reset(SHA1Context *ctx, XboxEEPROMVersion ver, bool first) {
    ctx->msg_blk_index = 0;
    ctx->computed = false;
    ctx->length = 512;

    // https://web.archive.org/web/20040618164907/http://www.xbox-linux.org/down/The%20Middle%20Message-1a.pdf
    switch (ver) {
    case XBOX_EEPROM_VERSION_D:
        if (first) {
            sha1_fill(ctx, 0x85F9E51A, 0xE04613D2,
                0x6D86A50C, 0x77C32E3C, 0x4BD717A4);
        } else {
            sha1_fill(ctx, 0x5D7A9C6B, 0xE1922BEB,
                0xB82CCDBC, 0x3137AB34, 0x486B52B3);
        }   
        break;
    case XBOX_EEPROM_VERSION_R2:
        if (first) {
            sha1_fill(ctx, 0x39B06E79, 0xC9BD25E8,
                0xDBC6B498, 0x40B4389D, 0x86BBD7ED);
        } else {
            sha1_fill(ctx, 0x9B49BED3, 0x84B430FC,
                0x6B8749CD, 0xEBFE5FE5, 0xD96E7393);
        }   
        break;
    case XBOX_EEPROM_VERSION_R3:
        if (first) {
            sha1_fill(ctx, 0x8058763A, 0xF97D4E0E,
                0x865A9762, 0x8A3D920D, 0x08995B2C);
        } else {
            sha1_fill(ctx, 0x01075307, 0xA2f1E037,
                0x1186EEEA, 0x88DA9992, 0x168A5609);
        }   
        break;
    default: // default to 1.0 version
        if (first) {
            sha1_fill(ctx, 0x72127625, 0x336472B9,
                0xBE609BEA, 0xF55E226B, 0x99958DAC);
        } else {
            sha1_fill(ctx, 0x76441D41, 0x4DE82659,
                0x2E8EF85E, 0xB256FACA, 0xC4FE2DE8);
        }    
    }
}

static void xbox_sha1_compute(SHA1Context *ctx, XboxEEPROMVersion ver,
    uint8_t *data, size_t len, uint8_t *hash) {
    xbox_sha1_reset(ctx, ver, true);
    sha1_input(ctx, data, len);
    sha1_result(ctx, ctx->msg_blk);
    xbox_sha1_reset(ctx, ver, false);
    sha1_input(ctx, ctx->msg_blk, 20);
    sha1_result(ctx, hash);
}

bool xbox_eeprom_generate(const char *file, XboxEEPROMVersion ver) {
    XboxEEPROM e;
    memset(&e, 0, sizeof(e));

    // set default North American and NTSC-M region settings
    e.region = cpu_to_le32(1);
    e.video_standard = cpu_to_le32(0x00400100);

    // randomize hardware information
    qcrypto_random_bytes(e.confounder, sizeof(e.confounder), &error_fatal);
    qcrypto_random_bytes(e.hdd_key, sizeof(e.hdd_key), &error_fatal);
    qcrypto_random_bytes(e.online_key, sizeof(e.online_key), &error_fatal);
    memcpy(e.mac, "\x00\x50\xF2", 3);
    qcrypto_random_bytes(e.mac + 3, sizeof(e.mac) - 3, &error_fatal);

    // Generate a realistic North American Xbox serial: LNNNNNNYWWFF (12 digits)
    // L = line, N = unit, Y = year, W = week, F = factory
    {
        // Weeks counted linearly. y is the year since 2000 (the Y digit).
        #define XBOX_WEEK(y, w) ((y) * 52 + (w) - 1)

        // Approximate windows for 110V/NTSC production, split by the hardware
        // revision that matches each EEPROM version.
        static const struct {
            XboxEEPROMVersion ver;
            const char *code;
            int first, last, lines, units;  // units: max per week
        } factories[] = {
            // 1.0: Mexico until just before its switch to 1.1, and Hungary
            { XBOX_EEPROM_VERSION_R1, "02", XBOX_WEEK(1, 40), XBOX_WEEK(2, 39), 6,
              110000 },
            { XBOX_EEPROM_VERSION_R1, "03", XBOX_WEEK(1, 40), XBOX_WEEK(1, 52), 4,
              95000 },
            // 1.1 - 1.4: late Mexico and China
            { XBOX_EEPROM_VERSION_R2, "02", XBOX_WEEK(2, 45), XBOX_WEEK(2, 52), 6,
              110000 },
            { XBOX_EEPROM_VERSION_R2, "05", XBOX_WEEK(2, 45), XBOX_WEEK(4, 13), 6,
              100000 },
            // 1.6: China
            { XBOX_EEPROM_VERSION_R3, "05", XBOX_WEEK(4, 14), XBOX_WEEK(5, 35), 6,
              100000 },
        };
        G_STATIC_ASSERT(sizeof(e.serial) == 12);

        // Debug kits have no retail serial scheme, so borrow the 1.0 one
        XboxEEPROMVersion hw =
            ver == XBOX_EEPROM_VERSION_D ? XBOX_EEPROM_VERSION_R1 : ver;

        // Weight factories by window length
        int total = 0;
        for (int i = 0; i < G_N_ELEMENTS(factories); i++) {
            if (factories[i].ver == hw) {
                total += factories[i].last - factories[i].first + 1;
            }
        }
        g_assert(total > 0);

        int f;
        int pick = g_random_int_range(0, total);      // end is exclusive
        for (f = 0; f < G_N_ELEMENTS(factories); f++) {
            if (factories[f].ver != hw) {
                continue;
            }
            int weeks = factories[f].last - factories[f].first + 1;
            if (pick < weeks) {
                break;
            }
            pick -= weeks;
        }

        int when = factories[f].first + pick;
        int year = when / 52;
        int week = when % 52 + 1;
        int line = g_random_int_range(1, factories[f].lines + 1);

        // Mexico lines 1 and 6 moved to China around April 2002
        if (strcmp(factories[f].code, "02") == 0 && when >= XBOX_WEEK(2, 14)) {
            line = g_random_int_range(2, 6);         // 2..5
        }

        int unit = g_random_int_range(1, factories[f].units + 1);

        char buf[13];                                 // 12 digits + NUL
        snprintf(buf, sizeof(buf), "%1d%06d%1d%02d%s",
                 line, unit, year, week, factories[f].code);
        memcpy(e.serial, buf, sizeof(e.serial));      // field has no NUL

        #undef XBOX_WEEK
    }

    // FIXME: temporarily set default US Eastern time zone and English language
    // Bias is +300 minutes (UTC-5), names are EST/EDT. DST runs from the
    // second Sunday of March to the first Sunday of November, at 2am.
    memcpy(e.user_section, "\x2C\x01\x00\x00\x45\x53\x54\x00\x45\x44\x54\x00" \
    "\x00\x00\x00\x00\x00\x00\x00\x00\x0B\x01\x00\x02\x03\x02\x00\x02\x00\x00" \
    "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\xC4\xFF\xFF\xFF", 44);
    *(uint32_t*)(e.user_section + 0x2C) = cpu_to_le32(1);

    // Video flags (EEPROM offset 0x94): widescreen + 480p + 720p enabled.
    // Add 0x00040000 for 1080i if wanted.
    *(uint32_t*)(e.user_section + 0x30) =
        cpu_to_le32(0x00010000 |   // widescreen (16:9)
                    0x00080000 |   // 480p
                    0x00020000);   // 720p

    // update checksums
    e.checksum = cpu_to_le32(xbox_eeprom_crc(e.serial, 0x2C));
    e.user_checksum = cpu_to_le32(xbox_eeprom_crc(e.user_section, 0x5C));

    // encrypt security section
    RC4Context rctx;
    SHA1Context sctx;
    uint8_t seed[20];
    xbox_sha1_compute(&sctx, ver, e.confounder, 0x1C, e.hash);
    xbox_sha1_compute(&sctx, ver, e.hash, sizeof(e.hash), seed);
    rc4_init(&rctx, seed, sizeof(seed));
    rc4_crypt(&rctx, e.confounder, 0x1C);

    // save to file
    FILE *fd = qemu_fopen(file, "wb");
    if (fd == NULL) {
        return false;
    }

    bool success = fwrite(&e, sizeof(e), 1, fd) == 1;
    fclose(fd);
    return success;
}
