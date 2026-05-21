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

#include <stdbool.h>

/**
 * enum storage_integrity - Data integrity modes for filesystems
 * @STORAGE_INTEGRITY_NONE:          REE may alter written data by rolling it
 *                                   back to a previously written state.
 * @STORAGE_INTEGRITY_TAMPER_DETECT: REE may roll back written data, but changes
 *                                   will be detected and reported as an error
 *                                   on read.
 * @STORAGE_INTEGRITY_TAMPER_PROOF:  REE may prevent operations, but cannot
 *                                   alter data once written.
 */
enum storage_integrity {
    STORAGE_INTEGRITY_NONE,
    STORAGE_INTEGRITY_TAMPER_DETECT,
    STORAGE_INTEGRITY_TAMPER_PROOF,
};

/**
 * struct storage_fs_reqs - A client's requirements for filesystem properties.
 * @integrity:       the data integrity the client needs for this fs.
 * @available_early: whether fs is available during Android boot, before
 *                   userdata is mounted. If false, client only needs the fs to
 *                   be available after userdata is mounted.
 * @persistent:      whether fs data persists across factory reset
 */
struct storage_fs_reqs {
    enum storage_integrity integrity;
    bool available_early;
    bool persistent;
};

/**
 * storage_fs_reqs_equal - Check whether two filesystem requirements are equal.
 * @a: The first set of requirements.
 * @b: The second set of requirements.
 *
 * Returns: true if the requirements are equal, false otherwise.
 */
static inline bool storage_fs_reqs_equal(struct storage_fs_reqs a,
                                         struct storage_fs_reqs b) {
    return a.integrity == b.integrity &&
           a.available_early == b.available_early &&
           a.persistent == b.persistent;
}
