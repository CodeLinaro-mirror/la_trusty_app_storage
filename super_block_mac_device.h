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
 * struct super_block_mac_device - Device used to load and store a super block
 *                                 mac found in external storage.
 * @get:            Pointer to function to get a super block mac in external
 *                  storage.
 * @set:            Pointer to function to set a super block mac in external
 *                  storage.
 */
struct super_block_mac_device {
    /**
     * get - Get super block mac in external storage.
     * @flags:    Flags to populate.
     * @mac:      Pointer to the mac to populate.
     *
     * Return: 0 on success, -1 otherwise.
     */
    int (*get)(uint8_t* flags, struct mac* mac);

    /**
     * set - Set super block mac in external storage.
     * @flags:    Flags to store.
     * @mac:      Pointer to the mac to store.
     *
     * Return: 0 on success, -1 otherwise.
     */
    int (*set)(const uint8_t flags, const struct mac* mac);
};
