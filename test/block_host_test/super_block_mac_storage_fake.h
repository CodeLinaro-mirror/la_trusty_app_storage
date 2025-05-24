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

#include <stdint.h>

#include <storage_internal/super_block_mac_device.h>

int fake_super_block_mac_get(struct super_block_mac_device* dev,
                             uint8_t* flags,
                             struct mac* mac);
int fake_super_block_mac_set(struct super_block_mac_device* dev,
                             const uint8_t flags,
                             const struct mac* mac);
int fake_super_block_mac_delete(struct super_block_mac_device* dev);

void fake_super_block_mac_test_reset(void);