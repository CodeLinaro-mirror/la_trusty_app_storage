/*
 * Copyright (C) 2021 The Android Open Source Project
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

#define _GNU_SOURCE /* for asprintf */

#include "storageproxy_shim.h"

#include <errno.h>
#include <fcntl.h>
#include <interface/storage/storage.h>
#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <trusty_log.h>
#include <uapi/err.h>
#include <unistd.h>

#include "rpmb.h"
#include "rpmb_dev/rpmb_dev.h"
#include "tipc_service.h"

#define TLOG_TAG "ss-test"

#define DATA_DIRECTORY "rpmb_host_test_data"
#define PERSIST_DIRECTORY "persist"
#define RPMB_FILENAME "RPMB_DATA"
#define HOST_TEST_RPMB_SIZE 2048

static char data_directory[PATH_MAX];
static struct rpmb_dev_state rpmb_state = {
        .data_fd = -1,
};
const struct checkpoint_state kInitialCheckpointState = {
        .state = CHECKPOINT_STATE_DONE,
        .boot_slot = 0,
};
static struct checkpoint_state checkpoint = kInitialCheckpointState;

/* If >0 silently ignore writes to NS backing data files. */
static int ignore_next_ns_write_count = 0;
void ignore_next_ns_writes(int count) {
    ignore_next_ns_write_count = count;
}

static int construct_ns_paths(char** ns_path, char** ns_backup_path) {
    int rc;

    rc = asprintf(ns_path, "%s/0", data_directory);
    if (rc < 0) {
        goto err_ns_path;
    }

    rc = asprintf(ns_backup_path, "%s/backup-0", data_directory);
    if (rc < 0) {
        goto err_ns_backup_path;
    }
    return NO_ERROR;

err_ns_backup_path:
    free(*ns_path);
err_ns_path:
    return rc;
}

bool init_rpmb_state(const char* base_directory) {
    int rc;
    bool res = false;
    rc = snprintf(data_directory, PATH_MAX - 1, "%s/%s", base_directory,
                  DATA_DIRECTORY);
    if (rc < 0) {
        goto err_mkdir;
    }
    data_directory[PATH_MAX - 1] = '\0';
    rc = mkdir(data_directory, S_IWUSR | S_IRUSR | S_IXUSR);
    if (rc < 0) {
        if (errno != EEXIST) {
            goto err_mkdir;
        }
    }

    char* ns_path;
    char* ns_backup_path;
    rc = construct_ns_paths(&ns_path, &ns_backup_path);
    if (rc < 0) {
        goto err_construct_ns_paths;
    }

    /* Remove the non-secure data file */
    rc = remove(ns_path);
    if (rc < 0) {
        if (errno != ENOENT) {
            goto err_rm_ns_file;
        }
    }

    /* Remove the backup non-secure data file */
    rc = remove(ns_backup_path);
    if (rc < 0) {
        if (errno != ENOENT) {
            goto err_rm_ns_backup_file;
        }
    }

#if HAS_FS_TDP
    char* tdp_directory =
            malloc(strlen(data_directory) + sizeof(PERSIST_DIRECTORY) + 2);
    if (!tdp_directory) {
        goto err_alloc_tdp;
    }
    rc = sprintf(tdp_directory, "%s/%s", data_directory, PERSIST_DIRECTORY);
    if (rc < 0) {
        goto err_tdp_dirname;
    }
    rc = mkdir(tdp_directory, S_IWUSR | S_IRUSR | S_IXUSR);
    if (rc < 0) {
        if (errno != EEXIST) {
            goto err_tdp_mkdir;
        }
    }

    /* Remove the TDP data file */
    char* tdp_path;
    rc = asprintf(&tdp_path, "%s/0", tdp_directory);
    if (rc < 0) {
        goto err_rm_tdp_file;
    }
    rc = remove(tdp_path);
    if (rc < 0) {
        if (errno != ENOENT) {
            goto err_rm_tdp_file;
        }
    }
#endif

    char* rpmb_filename =
            malloc(strlen(data_directory) + sizeof(RPMB_FILENAME) + 2);
    if (!rpmb_filename) {
        goto err_alloc_rpmb;
    }
    rc = sprintf(rpmb_filename, "%s/%s", data_directory, RPMB_FILENAME);
    if (rc < 0) {
        goto err_rpmb_filename;
    }
    rpmb_state.data_fd =
            open(rpmb_filename, O_RDWR | O_CREAT | O_TRUNC, S_IWUSR | S_IRUSR);
    if (rpmb_state.data_fd < 0) {
        fprintf(stderr, "storageproxy_shim: Could not open backing file\n");
        goto err_open_rpmb;
    }

    /* Create new rpmb data file */
    if (rpmb_state.header.max_block == 0) {
        rpmb_state.header.max_block = HOST_TEST_RPMB_SIZE - 1;
    }
    rc = write(rpmb_state.data_fd, &rpmb_state.header,
               sizeof(rpmb_state.header));
    if (rc != sizeof(rpmb_state.header)) {
        fprintf(stderr,
                "storageproxy_shim: Failed to write rpmb data file: %d, %s\n",
                rc, strerror(errno));
        goto err_write_rpmb;
    }

    res = true;

err_write_rpmb:
err_open_rpmb:
err_rpmb_filename:
    free(rpmb_filename);
err_alloc_rpmb:
#if HAS_FS_TDP
err_rm_tdp_file:
    free(tdp_path);
err_tdp_mkdir:
err_tdp_dirname:
    free(tdp_directory);
err_alloc_tdp:
#endif
err_rm_ns_backup_file:
err_rm_ns_file:
    free(ns_backup_path);
    free(ns_path);
err_construct_ns_paths:
err_mkdir:
    return res;
}

void destroy_rpmb_state() {
    if (rpmb_state.data_fd >= 0) {
        close(rpmb_state.data_fd);
        rpmb_state.data_fd = -1;
    }
}

void fail_next_rpmb_writes(int count, bool commit_writes) {
    rpmb_state.fail_next_writes = count;
    rpmb_state.commit_failed_writes = commit_writes;
}

void fail_next_rpmb_reads(int count) {
    rpmb_state.fail_next_reads = count;
}

void fail_next_rpmb_get_counters(int count) {
    rpmb_state.fail_next_get_counters = count;
}

int rpmb_send(void* mmc_handle,
              void* reliable_write_buf,
              size_t reliable_write_size,
              void* write_buf,
              size_t write_buf_size,
              void* read_buf,
              size_t read_buf_size,
              bool sync,
              bool ensure_no_checkpoint) {
    if (ensure_no_checkpoint && checkpoint.state == CHECKPOINT_STATE_POSSIBLE) {
        fprintf(stderr,
                "shim %s: ensure_no_checkpoint set but checkpointing possible\n",
                __func__);
        return ERR_GENERIC;
    }

    rpmb_state.res_count = read_buf_size / sizeof(struct rpmb_packet);
    assert(rpmb_state.res_count <= MAX_PACKET_COUNT);
    rpmb_state.cmd_count =
            (reliable_write_size + write_buf_size) / sizeof(struct rpmb_packet);
    assert(rpmb_state.cmd_count <= MAX_PACKET_COUNT);

    size_t cmd_index = reliable_write_size / sizeof(struct rpmb_packet);
    memcpy(&rpmb_state.cmd[0], reliable_write_buf, reliable_write_size);
    memcpy(&rpmb_state.cmd[cmd_index], write_buf, write_buf_size);

    rpmb_dev_process_cmd(&rpmb_state);

    memcpy(read_buf, rpmb_state.res, read_buf_size);
    return NO_ERROR;
}

int ns_open_file(handle_t ipc_handle,
                 const char* fname,
                 ns_handle_t* handlep,
                 bool create) {
    int rc;
    char* path = malloc(strlen(data_directory) + strlen(fname) + 2);
    if (!path) {
        rc = ERR_NO_MEMORY;
        goto err;
    }
    rc = sprintf(path, "%s/%s", data_directory, fname);
    if (rc < 0) {
        TLOGE("%s: asprintf failed\n", __func__);
        rc = ERR_GENERIC;
        goto err;
    }

    int flags = O_RDWR;
    rc = open(path, flags, S_IWUSR | S_IRUSR);
    if (create && rc == -1 && errno == ENOENT) {
        flags |= O_CREAT;
        rc = open(path, flags, S_IWUSR | S_IRUSR);
    }
    if (rc < 0) {
        fprintf(stderr, "shim %s: open of file %s failed: %s\n", __func__, path,
                strerror(errno));
        goto err;
    }
    *handlep = rc;
    rc = 0;

err:
    if (path) {
        free(path);
    }
    return rc;
}

void ns_close_file(handle_t ipc_handle, ns_handle_t handle) {
    int fd = handle;
    close(fd);
}

/* Helpers from storageproxyd */
static ssize_t write_with_retry(int fd,
                                const void* buf_,
                                size_t size,
                                off_t offset) {
    ssize_t rc;
    const uint8_t* buf = buf_;

    while (size > 0) {
        rc = pwrite(fd, buf, size, offset);
        if (rc < 0)
            return rc;
        size -= rc;
        buf += rc;
        offset += rc;
    }
    return 0;
}

static ssize_t read_with_retry(int fd, void* buf_, size_t size, off_t offset) {
    ssize_t rc;
    size_t rcnt = 0;
    uint8_t* buf = buf_;

    while (size > 0) {
        rc = pread(fd, buf, size, offset);
        if (rc < 0)
            return rc;
        if (rc == 0)
            break;
        size -= rc;
        buf += rc;
        offset += rc;
        rcnt += rc;
    }
    return rcnt;
}

static enum storage_err translate_errno(int error) {
    enum storage_err result;
    switch (error) {
    case 0:
        result = NO_ERROR;
        break;
    case EBADF:
    case EINVAL:
    case ENOTDIR:
    case EISDIR:
    case ENAMETOOLONG:
        result = ERR_NOT_VALID;
        break;
    default:
        result = ERR_GENERIC;
        break;
    }

    return result;
}

int ns_get_max_size(handle_t ipc_handle,
                    ns_handle_t handle,
                    data_block_t* size) {
    assert(size != NULL);
    *size = 0x10000000000;
    return 0;
}

int ns_read_pos(handle_t ipc_handle,
                ns_handle_t handle,
                ns_off_t pos,
                void* data,
                int data_size) {
    if (read_with_retry(handle, data, data_size, pos) != data_size) {
        fprintf(stderr, "shim %s: read failed: %s\n", __func__,
                strerror(errno));
        return translate_errno(errno);
    }
    return data_size;
}

int ns_write_pos(handle_t ipc_handle,
                 ns_handle_t handle,
                 ns_off_t pos,
                 const void* data,
                 int data_size,
                 bool sync,
                 bool ensure_no_checkpoint) {
    if (ignore_next_ns_write_count > 0) {
        if (ignore_next_ns_write_count != INT_MAX) {
            ignore_next_ns_write_count--;
        }
        return data_size;
    }

    if (ensure_no_checkpoint && checkpoint.state == CHECKPOINT_STATE_POSSIBLE) {
        return ERR_GENERIC;
    }

    if (write_with_retry(handle, data, data_size, pos)) {
        fprintf(stderr, "shim %s: write failed: %s\n", __func__,
                strerror(errno));
        return translate_errno(errno);
    }
    return data_size;
}

static int copy(int src, int dst) {
    uint8_t buf[256];
    ssize_t buf_read;
    ssize_t buf_written;
    ssize_t rc;

    do {
        rc = read(src, &buf, sizeof(buf));
        if (rc < 0) {
            fprintf(stderr, "shim %s: read from fd %d failed: %s\n", __func__,
                    src, strerror(errno));
            return ERR_GENERIC;
        }
        buf_read = rc;
        buf_written = 0;

        do {
            rc = write(dst, &buf + buf_written, buf_read - buf_written);
            if (rc < 0) {
                fprintf(stderr, "shim %s: write to fd %d failed: %s\n",
                        __func__, dst, strerror(errno));
                return ERR_GENERIC;
            }
            buf_written += rc;
        } while (buf_read > buf_written);
    } while (buf_read > 0);

    return NO_ERROR;
}

static int copy_path(char* src, char* dst) {
    int fd_src;
    int fd_dst;
    int rc;

    rc = open(src, O_RDONLY);
    if (rc < 0) {
        fprintf(stderr, "shim %s: open of file %s failed: %s\n", __func__, src,
                strerror(errno));
        goto err_open_src;
    }
    fd_src = rc;

    rc = open(dst, O_CREAT | O_EXCL | O_WRONLY | O_TRUNC, S_IWUSR | S_IRUSR);
    if (rc < 0) {
        fprintf(stderr, "shim %s: open of file %s failed: %s\n", __func__, dst,
                strerror(errno));
        goto err_open_dst;
    }
    fd_dst = rc;

    rc = copy(fd_src, fd_dst);
    if (rc < 0) {
        goto err_copy;
    }

err_copy:
    close(fd_dst);
err_open_dst:
    close(fd_src);
err_open_src:
    return rc;
}

int move(const char* src, const char* dst) {
    int rc;

    rc = rename(src, dst);
    if (rc < 0) {
        fprintf(stderr,
                "shim %s: rename file failed: %s\n\tsrc: %s\n\tdst: %s\n",
                __func__, strerror(errno), src, dst);
        goto err_rename;
    }

    return NO_ERROR;

err_rename:
    return rc;
}

void save_current_ns_state() {
    int rc;
    char* ns_path;
    char* ns_backup_path;

    rc = construct_ns_paths(&ns_path, &ns_backup_path);
    assert(rc == NO_ERROR);

    rc = copy_path(ns_path, ns_backup_path);
    assert(rc == NO_ERROR);

    free(ns_path);
    free(ns_backup_path);
}

void roll_back_ns_state() {
    int rc;
    char* ns_path;
    char* ns_backup_path;

    rc = construct_ns_paths(&ns_path, &ns_backup_path);
    assert(rc == NO_ERROR);

    rc = move(ns_backup_path, ns_path);
    assert(rc == NO_ERROR);

    free(ns_path);
    free(ns_backup_path);
}

void set_proxy_checkpoint_state(const struct checkpoint_state* new_state) {
    checkpoint = *new_state;
}

#if STORAGE_SUPPORT_STAGE_DURING_UDC
int ns_get_checkpoint_state(handle_t ipc_handle,
                            struct checkpoint_state* result) {
    *result = checkpoint;
    return NO_ERROR;
}
#endif /* STORAGE_SUPPORT_STAGE_DURING_UDC */
