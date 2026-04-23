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

#define STORAGE_MAX_BUFFER_SIZE 4096
#define STORAGE_MAX_OPEN_FILES (128)

static_assert(
        TRUSTY_SHIPPING_API_LEVEL <= TRUSTY_API_LEVEL,
        "The device didn't come from the future; the API level it shipped with "
        "can't be higher than the API level of the current build.");

/**
 * define FS_DIR_MAX_LEN - maximum length (in chars) of a file's directory name.
 *
 * Includes a terminating path separator, but does not include a terminating NUL
 * character.
 *
 * The directory name includes all the info Storage uses to isolate files from
 * different sessions when their clients and/or fs are different.
 */
#define FS_DIR_MAX_LEN (32 + 1 /* path separator */)

#if TRUSTY_API_LEVEL < 202604
/*
 * The legacy max path length is the largest path that will fit in a 256 byte
 * block's file entry.
 */
#define FS_CLIENT_PATH_MAX_LEN 158
#else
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
