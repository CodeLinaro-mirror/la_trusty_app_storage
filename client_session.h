/*
 * Copyright (C) 2023 The Android Open Source Project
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

#include "storage_limits.h"
#include "transaction.h"

/* SCSC (Storage Client Session Context) */
#define STORAGE_CLIENT_SESSION_MAGIC 0x53435343

struct storage_file_handle;

/**
 * struct storage_client_session - Structure that tracks state associated with a
 * session.
 *
 * @magic:          Set to STORAGE_CLIENT_SESSION_MAGIC.
 * @tr:             The transaction this session will use for file operations.
 * @files:          Array of file handles associated with the session.
 * @files_count:    Number of file handles.
 * @client_dir_len: The length of @client_dir.
 * @client_dir:     The prefix to use for this client's files. When a client
 *                  opens a file, this prefix is prepended to the
 *                  client-provided file name to keep the file isolated from
 *                  other clients.
 */
struct storage_client_session {
    uint32_t magic;
    struct transaction tr;
    struct storage_file_handle** files;
    size_t files_count;
    size_t client_dir_len;
    char client_dir[FS_DIR_MAX_SIZE];
};
