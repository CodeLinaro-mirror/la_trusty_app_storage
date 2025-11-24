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

#include "rpmb_super_block_mac.h"

#include <assert.h>
#include <rpmb.h>
#include <rpmb_key.h>
#include <stddef.h>
#include <stdio.h>
#include <storage_internal/mac.h>
#include <storage_internal/super_block_mac_device.h>
#include <string.h>

#define SS_ERR(args...) fprintf(stderr, "ss: " args)

#define SUPER_BLOCK_MAC_IS_SET_FLAG 0x80

/* One RPMB block for td, one for tdp */
#define TD_RPMB_BLOCK 1
#define TDP_RPMB_BLOCK 2

static struct rpmb_state* rpmb_super_block_mac_rpmb_state = NULL;

static const uint64_t kSuperBlockMacMagic = 0x50524d4241434d53; /* "RPMBACS" */

/**
 * struct rpmb_super_block_mac_data - Data structure stored an RPMB block.
 * @magic:  Must be %kSuperBlockMacMagic. Magic value to identify valid data.
 *          This is used because we don't know if the initial state is 0 or not.
 *          An implementation on top of a storage device that guarantees the
 *          initial state is 0 would not need this.
 * @flags:  Flags associated with the MAC, including a bit,
 *          %SUPER_BLOCK_MAC_IS_SET_FLAG to indicate if the MAC is set or
 *          deleted. Currently the caller uses the flags to indicate which of
 *          the two super blocks is valid.
 * @pad:    Padding to align fields and fill space.
 * @mac:    The MAC value of the super block indicated by the flags.
 * @unused: Padding to make the struct the minimum size expected by rpmb_read()
 *          and rpmb_write().
 */
struct rpmb_super_block_mac_data {
    uint64_t magic;
    uint8_t flags;
    uint8_t pad[7];
    struct mac mac;
    uint8_t unused[RPMB_BUF_SIZE - 16 - sizeof(struct mac)];
};
static_assert(sizeof(struct rpmb_super_block_mac_data) == RPMB_BUF_SIZE,
              "rpmb_super_block_mac_data size mismatch");

static uint16_t rpmb_super_block_dev_to_rpmb_block(
        struct super_block_mac_device* dev);

static int rpmb_super_block_mac_get(struct super_block_mac_device* dev,
                                    uint8_t* flags,
                                    struct mac* mac) {
    uint16_t rpmb_block = rpmb_super_block_dev_to_rpmb_block(dev);
    struct rpmb_super_block_mac_data data;
    int ret;

    assert(rpmb_super_block_mac_rpmb_state);
    assert(flags);
    assert(mac);

    ret = rpmb_read(rpmb_super_block_mac_rpmb_state, &data, rpmb_block, 1);
    if (ret < 0) {
        return SUPER_BLOCK_MAC_DEVICE_ERROR_COMMUNICATION;
    }

    *flags = data.flags;
    if (data.magic == kSuperBlockMacMagic &&
        data.flags & SUPER_BLOCK_MAC_IS_SET_FLAG) {
        memcpy(&mac->byte, &data.mac.byte, sizeof(struct mac));
    } else {
        return SUPER_BLOCK_MAC_DEVICE_ERROR_NOT_INITIALIZED;
    }

    return 0;
}

static int rpmb_super_block_mac_set(struct super_block_mac_device* dev,
                                    const uint8_t flags,
                                    const struct mac* mac) {
    uint16_t rpmb_block = rpmb_super_block_dev_to_rpmb_block(dev);
    struct rpmb_super_block_mac_data data = {
            .magic = kSuperBlockMacMagic,
            .flags = flags | SUPER_BLOCK_MAC_IS_SET_FLAG,
    };
    int ret;

    assert(rpmb_super_block_mac_rpmb_state);
    assert(mac);
    assert(!(flags & SUPER_BLOCK_MAC_IS_SET_FLAG));

    memcpy(&data.mac.byte, &mac->byte, sizeof(struct mac));

    /* TODO: Encrypt? */

    ret = rpmb_write(rpmb_super_block_mac_rpmb_state, &data, rpmb_block,
                     /*count=*/1,
                     /*sync=*/false, /*ensure_no_checkpoint=*/false);
    if (ret < 0) {
        return SUPER_BLOCK_MAC_DEVICE_ERROR_COMMUNICATION;
    }

    return 0;
}

static int rpmb_super_block_mac_delete(struct super_block_mac_device* dev) {
    uint16_t rpmb_block = rpmb_super_block_dev_to_rpmb_block(dev);
    struct rpmb_super_block_mac_data data;
    int ret;

    assert(rpmb_super_block_mac_rpmb_state);

    ret = rpmb_read(rpmb_super_block_mac_rpmb_state, &data, rpmb_block,
                    /*count=*/1);
    if (ret < 0) {
        return SUPER_BLOCK_MAC_DEVICE_ERROR_COMMUNICATION;
    }

    data.flags &= ~SUPER_BLOCK_MAC_IS_SET_FLAG;
    /* It is not required to reset the mac value. */

    ret = rpmb_write(rpmb_super_block_mac_rpmb_state, &data, rpmb_block,
                     /*count=*/1, /*sync=*/false,
                     /*ensure_no_checkpoint=*/false);
    if (ret < 0) {
        return SUPER_BLOCK_MAC_DEVICE_ERROR_COMMUNICATION;
    }

    return 0;
}

/**
 * super_block_mac_dev_td and super_block_mac_dev_tdp - Device instances for
 *                                                       super block MACs.
 *
 * These are referenced by name and therefore cannot be embedded into another
 * structure with implementation-specific data.
 */
struct super_block_mac_device super_block_mac_dev_td = {
        .get = rpmb_super_block_mac_get,
        .set = rpmb_super_block_mac_set,
        .delete_mac = rpmb_super_block_mac_delete,
};

struct super_block_mac_device super_block_mac_dev_tdp = {
        .get = rpmb_super_block_mac_get,
        .set = rpmb_super_block_mac_set,
        .delete_mac = rpmb_super_block_mac_delete,
};

/**
 * rpmb_super_block_dev_to_rpmb_block - Maps a super_block_mac_device instance
 * to an RPMB block number.
 * @dev: The super_block_mac_device instance.
 *
 * This function is needed because `super_block_mac_dev_td` and
 * `super_block_mac_dev_tdp` are referenced by name and cannot be embedded into
 * an implementation-specific struct where the corresponding RPMB block number
 * could be stored directly.
 *
 * Return: The RPMB block number corresponding to the super_block_mac_device
 * instance.
 */
static uint16_t rpmb_super_block_dev_to_rpmb_block(
        struct super_block_mac_device* dev) {
    if (dev == &super_block_mac_dev_td) {
        return TD_RPMB_BLOCK;
    } else {
        assert(dev == &super_block_mac_dev_tdp);
        return TDP_RPMB_BLOCK;
    }
}

int rpmb_super_block_mac_init(handle_t* mmc_handle,
                              const struct rpmb_key* rpmb_key,
                              hwkey_session_t hwkey_session) {
    int ret;

    ret = rpmb_init(&rpmb_super_block_mac_rpmb_state, mmc_handle);
    if (ret < 0) {
        SS_ERR("%s: rpmb_init failed (%d)\n", __func__, ret);
        goto err_rpmb_init;
    }

    ret = rpmb_key_init(rpmb_super_block_mac_rpmb_state, rpmb_key,
                        /*rpmb_key_block=*/0, hwkey_session);
    if (ret < 0) {
        SS_ERR("%s: block_device_tipc_init_rpmb_key failed (%d)\n", __func__,
               ret);
        goto err_init_rpmb_key;
    }
    return 0;

err_init_rpmb_key:
    rpmb_uninit(rpmb_super_block_mac_rpmb_state);
err_rpmb_init:
    return ret;
}

void rpmb_super_block_mac_uninit(void) {
    assert(rpmb_super_block_mac_rpmb_state);
    rpmb_uninit(rpmb_super_block_mac_rpmb_state);
}
