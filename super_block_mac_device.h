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

#pragma once

#include <stdint.h>

#include "crypt.h"

/**
 * enum super_block_mac_device_error - Possible error codes
 * @SUPER_BLOCK_MAC_DEVICE_ERROR_NOT_INITIALIZED: Not initialized error
 * @SUPER_BLOCK_MAC_DEVICE_ERROR_COMMUNICATION:   Communication error
 */
enum super_block_mac_device_error {
    SUPER_BLOCK_MAC_DEVICE_ERROR_NOT_INITIALIZED = -1,
    SUPER_BLOCK_MAC_DEVICE_ERROR_COMMUNICATION = -2,
};

/**
 * struct super_block_mac_device - Device used to load and store a super block
 *                                 mac found in external storage.
 * @get:            Pointer to function to get a super block mac in external
 *                  storage.
 * @set:            Pointer to function to set a super block mac in external
 *                  storage.
 * @delete_mac:     Pointer to function to delete a super block mac in external
 *                  storage.
 */
struct super_block_mac_device {
    /**
     * get - Get super block mac in external storage.
     * @super_block_mac_dev: The super block mac device containing get().
     * @flags:               Flags to populate.
     * @mac:                 Pointer to the mac to populate.
     *
     * If this function is called before the mac has been initialized, then
     * SUPER_BLOCK_MAC_DEVICE_ERROR_NOT_INITIALIZED will be returned with a
     * valid set of flags, and @mac will be left untouched.
     *
     * Return: 0 on success, &enum super_block_mac_device_error otherwise.
     */
    int (*get)(struct super_block_mac_device* super_block_mac_dev,
               uint8_t* flags,
               struct mac* mac);

    /**
     * set - Set super block mac in external storage.
     * @super_block_mac_dev: The super block mac device containing set().
     * @flags:               Flags to populate. The 7 lower bit are available
     *                       for use since the MSB is reserved and will trigger
     *                       an assert if set.
     * @mac:                 Pointer to the mac to store.
     *
     * Return: 0 on success, &enum super_block_mac_device_error otherwise.
     */
    int (*set)(struct super_block_mac_device* super_block_mac_dev,
               const uint8_t flags,
               const struct mac* mac);

    /**
     * delete_mac - Uninitialize super block mac in external storage.
     * @super_block_mac_dev: The super block mac device containing delete_mac().
     *
     * This function should ensure that the mac value cannot be used in the
     * future, but preserve the flags field to retain super block version
     * information. It is not required to reset the mac value.
     *
     * Return: 0 on success, &enum super_block_mac_device_error otherwise.
     */
    int (*delete_mac)(struct super_block_mac_device* super_block_mac_dev);
};
