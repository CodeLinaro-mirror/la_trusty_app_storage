/*
 * Copyright (C) 2025 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <storage_internal/super_block_mac_device.h>

#include "block_mac.h"
#include "crypt.h"

#define SUPER_BLOCK_MAC_IS_SET_FLAG 0x80

/* Local super block mac mock storage */
static uint8_t super_block_flags = 0;
static uint8_t super_block_mac[16] = {0};

int fake_super_block_mac_get(struct super_block_mac_device* dev,
                             uint8_t* flags,
                             struct mac* mac) {
    assert(mac);
    assert(flags);

    *flags = super_block_flags;
    if (!(super_block_flags & SUPER_BLOCK_MAC_IS_SET_FLAG)) {
        return SUPER_BLOCK_MAC_DEVICE_ERROR_NOT_INITIALIZED;
    }

    uint8_t* local_mac = (uint8_t*)&super_block_mac;
    memcpy(&mac->byte, local_mac, sizeof(struct mac));
    printf("%s: flags(0x%x), " MAC_PRINTF_STR "\n", __func__, *flags,
           UINT8_16_PRINTF_ARGS(local_mac));

    return 0;
}

int fake_super_block_mac_set(struct super_block_mac_device* dev,
                             const uint8_t flags,
                             const struct mac* mac) {
    assert(mac);

    /* Assert that we always set super block version n + 1 for debugging */
    assert((flags & 0x03) == (((super_block_flags & 0x03) + 1) & 0x03));

    super_block_flags = flags | SUPER_BLOCK_MAC_IS_SET_FLAG;
    uint8_t* local_mac = (uint8_t*)&super_block_mac;
    memcpy(local_mac, &mac->byte, sizeof(struct mac));
    printf("%s: flags (0x%x), " MAC_PRINTF_STR "\n", __func__, flags,
           UINT8_16_PRINTF_ARGS(local_mac));

    return 0;
}

int fake_super_block_mac_delete(struct super_block_mac_device* dev) {
    uint8_t old_super_block_flags = super_block_flags;
    super_block_flags = super_block_flags & ~SUPER_BLOCK_MAC_IS_SET_FLAG;
    memset(super_block_mac, 0, 16);
    printf("%s: flags (0x%02x) -> (0x%02x)\n", __func__, old_super_block_flags,
           super_block_flags);

    return 0;
}

void fake_super_block_mac_test_reset(void) {
    super_block_flags = 0;
    memset(super_block_mac, 0, 16);
}
