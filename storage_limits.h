/*
 * Copyright (C) 2013-2014 The Android Open Source Project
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

#include <uapi/trusty_peer_id.h>

#define STORAGE_MAX_BUFFER_SIZE 4096
#define STORAGE_MAX_OPEN_FILES (128)

static_assert(
        TRUSTY_SHIPPING_API_LEVEL <= TRUSTY_API_LEVEL,
        "The device didn't come from the future; the API level it shipped with "
        "can't be higher than the API level of the current build.");

#if TRUSTY_SHIPPING_API_LEVEL < 202604
/* Devices shipped pre-202604 have no filesystem isolation. */
#define FS_FILESYSTEM_ID_LEN (0)
#else
/**
 * define FS_FILESYSTEM_ID_LEN - the length of the filesystem ID path component.
 *
 * Includes the terminating path separator.
 */
#define FS_FILESYSTEM_ID_LEN                        \
    (1 /* persistence */ + 1 /* path separator */ + \
     2 /* integrity and availability */ + 1 /* path separator */)
#endif

#if TRUSTY_API_LEVEL < 202604
/*
 * Legacy clients primarily support UUID identifiers, which have a 32 character
 * string representation. Legacy clients _can_ support other peer ID types, but
 * only if a hexdump of the ID fits into that 32 chars. This means they must
 * have a size of at most 16 bytes, or equivalently, a trusty_peer_id::data size
 * of at most 8 bytes.
 */
#define FS_CLIENT_ID_MAX_BYTES ((size_t)16)

/*
 * The legacy max path length is the largest path that will fit in a 256 byte
 * block's file entry.
 */
#define FS_CLIENT_PATH_MAX_LEN 158
#else
/*
 * Starting with API level 202604, clients can support any peer ID type that
 * fits in a trusty_peer_id_storage. Since Storage TA accepts clients using a
 * trusty_peer_id_storage, it can't actually observe a larger ID type.
 */
#define FS_CLIENT_ID_MAX_BYTES sizeof(struct trusty_peer_id_storage)

/**
 * define FS_CLIENT_PATH_MAX_LEN - maximum length (in chars) of a file's
 * client-facing path.
 *
 * Does not include a terminating NUL character.
 */
#define FS_CLIENT_PATH_MAX_LEN 255
#endif

/* Derived constants below. */

/**
 * define FS_CLIENT_ID_MAX_LEN - maximum length (in chars) of a client
 * identifier path component.
 *
 * Does not include space for a path separator or a terminating nul.
 */
#define FS_CLIENT_ID_MAX_LEN (2 * FS_CLIENT_ID_MAX_BYTES)

static_assert(FS_CLIENT_ID_MAX_LEN >= 32,
              "FS_CLIENT_ID_MAX_LEN must be large enough to hold a legacy UUID "
              "string.");

/**
 * define FS_DIR_MAX_LEN - maximum length (in chars) of a file's directory name.
 *
 * Includes a terminating path separator, but does not include a terminating NUL
 * character.
 *
 * The directory name includes all the info Storage uses to isolate files from
 * different sessions when their clients and/or fs are different.
 */
#define FS_DIR_MAX_LEN \
    (FS_FILESYSTEM_ID_LEN + FS_CLIENT_ID_MAX_LEN + 1 /* path separator */)

/**
 * define FS_DIR_MAX_SIZE - the size required for a char array to contain the
 * name of a file's directory.
 *
 * Includes space for both a terminating path separator and a NUL character.
 */
#define FS_DIR_MAX_SIZE (FS_DIR_MAX_LEN + 1 /* nul terminator */)
/**
 * define FS_CLIENT_PATH_MAX_SIZE - the size required for a char array to
 * contain a file's client-facing path.
 *
 * Includes space for a terminating NUL character.
 */
#define FS_CLIENT_PATH_MAX_SIZE \
    (FS_CLIENT_PATH_MAX_LEN + 1 /* nul terminator */)
/**
 * define FS_PATH_MAX_SIZE - the size required for a char array to contain a
 * file's path (its directory name, file name, and a path separator between
 * them).
 *
 * Includes space for a terminating NUL character.
 */
#define FS_PATH_MAX_SIZE \
    (FS_DIR_MAX_LEN + FS_CLIENT_PATH_MAX_LEN + 1 /* nul terminator */)
