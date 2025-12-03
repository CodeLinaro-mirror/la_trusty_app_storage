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

#include <lib/hwkey/hwkey.h>
#include <stdint.h>

struct rpmb_key;
struct rpmb_state;

/**
 * rpmb_key_init() - Initialize rpmb_key
 * @state:           The rpmb state from rpmb_init().
 * @rpmb_key:        The rpmb key if WITH_HKDF_RPMB_KEY is false.
 * @rpmb_key_block:  The rpmb block number where the rpmb key seed is stored if
 *                   WITH_HKDF_RPMB_KEY is true.
 * @hwkey_session:   The hwkey session handle.
 *
 * Return: NO_ERROR on success, error code less than 0 on error.
 */
int rpmb_key_init(struct rpmb_state* state,
                  const struct rpmb_key* rpmb_key,
                  uint16_t rpmb_key_block,
                  hwkey_session_t hwkey_session);


