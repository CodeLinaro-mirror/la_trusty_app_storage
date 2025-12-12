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

#pragma once

/**
 * enum checkpoint_kind - Decribes whether there is currently data checkpointing
 *
 * @CHECKPOINT_STATE_UNKNOWN:  storageproxyd was unable to determine the
 *                             checkpoint status. (Maybe it couldn't connect to
 *                             vold?) Fall back to the legacy behavior of trying
 *                             to commit and possibly failing superblock writes.
 * @CHECKPOINT_STATE_DONE:     There is no checkpoint active.
 * @CHECKPOINT_STATE_POSSIBLE: There may be a checkpoint active. Either /data is
 *                             not mounted yet, so we don't know, or it is
 *                             mounted and there is an active checkpoint.
 */
enum checkpoint_kind : uint8_t {
    CHECKPOINT_STATE_UNKNOWN,
    CHECKPOINT_STATE_DONE,
    CHECKPOINT_STATE_POSSIBLE,
};

/**
 * struct checkpoint_state - The state of data checkpointing as described by
 * storageproxyd
 *
 * @state:     Whether there currently is data checkpointing or not
 * @boot_slot: The currently booting/booted slot
 */
struct checkpoint_state {
    enum checkpoint_kind state;
    int32_t boot_slot;
};

struct checkpoint_device {
    /**
     * get_state() - Read the user data checkpoint state.
     * @checkpoint_dev: The checkpoint device containing get_state().
     * @result: Out-param. On successful return, contains the checkpoint state.
     *
     * Return:
     * * %true: get_state() succeeded. @result was was populated.
     * * %false: get_state() failed (eg. because storageproxy could not be
     *   reached) and @result was not populatated.
     */
    bool (*get_state)(struct checkpoint_device* checkpoint_dev,
                      struct checkpoint_state* result);
};
