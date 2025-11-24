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

#include <storage_internal/super_block_mac_device.h>
#include <lib/hwkey/hwkey.h>

struct rpmb_key;

int rpmb_super_block_mac_init(handle_t* mmc_handle,
                              const struct rpmb_key* rpmb_key,
                              hwkey_session_t hwkey_session);
void rpmb_super_block_mac_uninit(void);
