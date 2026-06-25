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

#include <inttypes.h>
#include <libgen.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <lib/tipc/tipc.h>
#include <lk/err_ptr.h>
#include <trusty_unittest.h>
#include <uapi/trusty_peer_id.h>
#include <uapi/trusty_uuid.h>

#include "block_cache.h"
#include "block_device_tipc.h"
#include "client.h"
#include "crypt.h"
#include "error_reporting_mock.h"
#include "file.h"
#include "rpmb.h"
#include "storage_limits.h"
#include "storageproxy_shim.h"
#include "tipc_service.h"
#include "transaction.h"

/* For BLOCK_CACHE_SIZE */
#include "block_cache_priv.h"

static struct key storage_test_key;
static struct block_device_tipc test_block_device;
static struct storage_tipc_service test_tipc_service;
static struct tipc_hset* hset;
static hwkey_session_t hwkey_session;

static bool print_test_verbose = false;

static inline void transaction_complete(struct transaction* tr) {
    return transaction_complete_etc(tr, /*update_checkpoint=*/false,
                                    /*stage_if_checkpoint=*/false);
}

static inline void transaction_complete_update_checkpoint(
        struct transaction* tr) {
    return transaction_complete_etc(tr, /*update_checkpoint=*/true,
                                    /*stage_if_checkpoint=*/false);
}

#if STORAGE_SUPPORT_STAGE_DURING_UDC
static inline void transaction_complete_maybe_stage(struct transaction* tr) {
    return transaction_complete_etc(tr, /*update_checkpoint=*/false,
                                    /*stage_if_checkpoint=*/true);
}
#endif /* STORAGE_SUPPORT_STAGE_DURING_UDC */

static void open_test_file_etc(struct transaction* tr,
                               struct storage_file_handle* file,
                               const char* path,
                               enum file_create_mode create,
                               enum file_op_result expected_result,
                               bool allow_repaired) {
    enum file_op_result result;
    /* TODO: parameterize the allow_repaired argument if needed */
    result = file_open(tr, path, file, create, allow_repaired);
    if (print_test_verbose) {
        printf("%s: lookup file %s, create %d, got %" PRIu64 ":\n", __func__,
               path, create, block_mac_to_block(tr, &file->block_mac));
    }

    if (expected_result != FILE_OP_SUCCESS && result == FILE_OP_SUCCESS) {
        file_close(file);
    }

    ASSERT_EQ(result, expected_result);
    ASSERT_EQ(true, result != FILE_OP_SUCCESS ||
                            block_mac_valid(tr, &file->block_mac));

test_abort:;
}

static void open_test_file(struct transaction* tr,
                           struct storage_file_handle* file,
                           const char* path,
                           enum file_create_mode create) {
    open_test_file_etc(tr, file, path, create, FILE_OP_SUCCESS, false);
}

/* run tests on already open file */
static void file_test_open(struct transaction* tr,
                           struct storage_file_handle* file,
                           int allocate,
                           int read,
                           int free,
                           int id) {
    int i;
    int* block_data_rw;
    struct obj_ref ref = OBJ_REF_INITIAL_VALUE(ref);
    const int* block_data_ro;
    size_t file_block_size = tr->fs->dev->block_size - sizeof(struct iv);

    if (allocate) {
        for (i = 0; i < allocate; i++) {
            block_data_rw = file_get_block_write(tr, file, i, true, &ref);
            if (!block_data_rw) {
                ASSERT_EQ(true, tr->failed);
                goto test_abort;
            }
            if (print_test_verbose) {
                printf("%s: allocate file block %d, %" PRIu64 ":\n", __func__,
                       i, data_to_block_num(block_data_rw));
            }
            /* TODO: store iv in file block map */
            block_data_rw = (void*)block_data_rw + sizeof(struct iv);
            // block_data_rw = block_get_cleared(block)+ sizeof(struct iv);
            block_data_rw[0] = i;
            block_data_rw[1] = ~i;
            block_data_rw[2] = id;
            block_data_rw[3] = ~id;
            file_block_put_dirty(tr, file, i,
                                 (void*)block_data_rw - sizeof(struct iv),
                                 &ref);
        }
        if (file->size < i * file_block_size) {
            file_set_size(tr, file, i * file_block_size);
        }
        ASSERT_GE(file->size, i * file_block_size);
        if (print_test_verbose) {
            printf("%s: allocated %d file blocks\n", __func__, i);
            file_print(tr, file);
        }
    }

    if (read) {
        for (i = 0;; i++) {
            block_data_ro = file_get_block(tr, file, i, &ref);
            if (!block_data_ro) {
                break;
            }
            if (print_test_verbose) {
                printf("%s: found file block %d, %" PRIu64 ":\n", __func__, i,
                       data_to_block_num(block_data_ro));
            }
            block_data_ro = (void*)block_data_ro + sizeof(struct iv);
            ASSERT_EQ(block_data_ro[0], i);
            ASSERT_EQ(block_data_ro[1], ~i);
            ASSERT_EQ(block_data_ro[2], id);
            ASSERT_EQ(block_data_ro[3], ~id);
            file_block_put((void*)block_data_ro - sizeof(struct iv), &ref);
        }
        ASSERT_EQ(i, read);
        ASSERT_GE(file->size, i * file_block_size);
    }

    if (free) {
        file_set_size(tr, file, 0);
        for (i = 0; i < free; i++) {
            block_data_ro = file_get_block(tr, file, i, &ref);
            if (block_data_ro) {
                file_block_put(block_data_ro, &ref);
                printf("%s: file block %d, %" PRIu64 " not deleted\n", __func__,
                       i, data_to_block_num(block_data_ro));
                break;
            }
        }
        if (print_test_verbose) {
            printf("%s: deleted %d file blocks\n", __func__, i);
            file_print(tr, file);
        }
        ASSERT_EQ(i, free);
    }

test_abort:;
}

static void file_test_commit(struct transaction* tr, bool commit) {
    if (commit) {
        transaction_complete(tr);

        ASSERT_EQ(false, tr->failed);
        transaction_activate(tr);
    }

test_abort:;
}

static void file_test_etc(struct transaction* tr,
                          bool commit,
                          bool allow_repaired,
                          const char* path,
                          enum file_create_mode create,
                          const char* move_path,
                          enum file_create_mode move_create,
                          int allocate,
                          int read,
                          int free,
                          bool delete,
                          int id) {
    enum file_op_result delete_res;
    struct storage_file_handle file;
    bool file_opened = false;

    open_test_file_etc(tr, &file, path, create, FILE_OP_SUCCESS,
                       allow_repaired);
    ASSERT_EQ(false, HasFatalFailure());
    if (tr->failed) {
        goto test_abort;
    }
    file_opened = true;

    file_test_commit(tr, commit);

    if (move_path) {
        file_move(tr, &file, move_path, move_create, allow_repaired);
        file_test_commit(tr, commit);
        path = move_path;
    }
    file_test_open(tr, &file, allocate, read, free, id);
    file_test_commit(tr, commit);

    if (delete) {
        if (print_test_verbose) {
            printf("%s: delete file %s, at %" PRIu64 ":\n", __func__, path,
                   block_mac_to_block(tr, &file.block_mac));
        }
        delete_res = file_delete(tr, path, allow_repaired);
        file_test_commit(tr, commit);
        ASSERT_EQ(FILE_OP_SUCCESS, delete_res);
    }

test_abort:;
    if (file_opened) {
        file_close(&file);
    }
}

static void file_test(struct transaction* tr,
                      const char* path,
                      enum file_create_mode create,
                      int allocate,
                      int read,
                      int free,
                      bool delete,
                      int id) {
    file_test_etc(tr, false, false, path, create, NULL, FILE_OPEN_NO_CREATE,
                  allocate, read, free, delete, id);
}

static void clear_all_pending_superblock_writes() {
    fail_next_rpmb_writes(0, false);

    struct fs* fs = NULL;

    fs = &test_block_device.tr_state_rpmb;
    if (fs->initial_super_block_tr) {
        transaction_initial_super_block_complete(fs->initial_super_block_tr);
        EXPECT_EQ(NULL, fs->initial_super_block_tr);
    }

#if HAS_FS_TDP
    fs = &test_block_device.tr_state_ns_tdp;
    if (fs->initial_super_block_tr) {
        transaction_initial_super_block_complete(fs->initial_super_block_tr);
        EXPECT_EQ(NULL, fs->initial_super_block_tr);
    }
#endif

    fs = &test_block_device.tr_state_ns;
    if (fs->initial_super_block_tr) {
        transaction_initial_super_block_complete(fs->initial_super_block_tr);
        EXPECT_EQ(NULL, fs->initial_super_block_tr);
    }
}

static void reset_repaired_flag(struct transaction* tr) {
    tr->fs->main_repaired = false;
    tr->fs->needs_full_scan = false;
    write_current_super_block(tr->fs, false);
    transaction_initial_super_block_complete(tr->fs->initial_super_block_tr);
}

static void remount_filesystems_etc(bool ns_rollback, bool checkpoint_ns) {
    handle_t null_handle = 0;
    int rc;

    storage_tipc_service_destroy(&test_tipc_service, &test_block_device);
    block_device_tipc_destroy(&test_block_device);

    if (ns_rollback) {
        roll_back_ns_state();
    }
    if (checkpoint_ns) {
        save_current_ns_state();
    }

    rc = block_device_tipc_init(&test_block_device, null_handle,
                                &storage_test_key, NULL, hwkey_session);
    ASSERT_EQ(rc, NO_ERROR);

    rc = storage_tipc_service_init(&test_tipc_service, &test_block_device,
                                   hset);
    ASSERT_EQ(rc, NO_ERROR);

test_abort:;
}

static void remount_filesystems() {
    return remount_filesystems_etc(/*ns_rollback=*/false,
                                   /*checkpoint_ns=*/false);
}
static void remount_filesystems_with_ns_rollback() {
    return remount_filesystems_etc(/*ns_rollback=*/true,
                                   /*checkpoint_ns=*/false);
}
static void remount_filesystems_with_checkpoint_ns() {
    return remount_filesystems_etc(/*ns_rollback=*/false,
                                   /*checkpoint_ns=*/true);
}

typedef struct transaction_test {
    struct transaction tr;
    int initial_super_block_version;
} StorageTest_t;

struct udc_test {
    struct transaction tr;
    bool use_fake_data_partition;
};

/* Test fixture for tests that begin with an active user data checkpoint. */
typedef struct udc_test StorageUdcTest_t;

/*
 * Test fixture for tests that begin with an active user data checkpoint, where
 * NS is backed by a simulated /data partition.
 */
typedef struct udc_test StorageUdcDataPartitionTest_t;

void udc_test_set_up(struct udc_test* state, bool use_fake_data_partition) {
    struct checkpoint_state updating_to_slot1 = {
            .state = CHECKPOINT_STATE_POSSIBLE,
            .boot_slot = 1,
    };

    state->use_fake_data_partition = use_fake_data_partition;

    fail_next_rpmb_writes(0, false);
    mock_error_report_clear();

    /* Set up a fake user data checkpoint and remount to notify "Storage TA." */
    set_proxy_checkpoint_state(&updating_to_slot1);
    if (state->use_fake_data_partition) {
        /*
         * If this filesystem is simulating being backed by /data, save the
         * current state of the filesystem so that we'll be able to roll back to
         * it if the update fails.
         */
        remount_filesystems_with_checkpoint_ns();
    } else {
        /*
         * If this filesystem is simulating being backed by a Trusty-owned
         * dedicated partition, it won't be rolled back if the update fails, so
         * we don't need to save anything.
         */
        remount_filesystems();
    }
    ASSERT_EQ(false, HasFatalFailure());

    transaction_init(&state->tr, *((struct fs**)GetParam()), true);

test_abort:;
}

/**
 * udc_test_fail_update() - Simulate the update failing (device reboots,
 * checkpoint rolled back).
 *
 * Doesn't do any client calls to make filesystem changes. Before calling,
 * @state->tr must be either complete or failed; this call will reactivate it.
 *
 * @state: State of the current test's fixture
 */
void udc_test_fail_update(struct udc_test* state) {
    struct checkpoint_state rollback_to_slot0 = {
            .state = CHECKPOINT_STATE_DONE,
            .boot_slot = 0,
    };

    transaction_free(&state->tr);
    set_proxy_checkpoint_state(&rollback_to_slot0);
    if (state->use_fake_data_partition) {
        /*
         * Simulate the filesystem getting automatically rolled back by Android
         * when the update fails.
         */
        remount_filesystems_with_ns_rollback();
    } else {
        /*
         * The filesystem is simulating being backed by a Trusty-owned
         * partition, so the update failure doesn't modify its contents.
         */
        remount_filesystems();
    }
    ASSERT_EQ(false, HasFatalFailure());
    transaction_init(&state->tr, *((struct fs**)GetParam()), true);

test_abort:;
}

/**
 * udc_test_complete_update() - Simulate the update completing successfully.
 *
 * Doesn't do any client calls to make filesystem changes, even if that leaves
 * staged changes uncommitted. Before calling, @state->tr must be either
 * complete or failed; this call will reactivate it.
 *
 * @state: State of the current test's fixture
 */
void udc_test_complete_update(StorageUdcTest_t* state) {
    struct checkpoint_state update_complete_slot1 = {
            .state = CHECKPOINT_STATE_DONE,
            .boot_slot = 1,
    };
    assert(!transaction_is_active(&state->tr));
    set_proxy_checkpoint_state(&update_complete_slot1);
    transaction_activate(&state->tr);
}

void udc_test_tear_down(struct udc_test* state) {
    if (transaction_is_active(&state->tr)) {
        transaction_fail(&state->tr);
    }
    transaction_free(&state->tr);

    /* Reset so other tests won't observe any unexpected checkpointing. */
    set_proxy_checkpoint_state(&kInitialCheckpointState);
    remount_filesystems();

    clear_all_pending_superblock_writes();
}

#define IS_TP() (_state->tr.fs == &test_block_device.tr_state_rpmb)
#define IS_TD() (_state->tr.fs == &test_block_device.tr_state_ns)

#if HAS_FS_TDP
#define IS_TDP() (_state->tr.fs == &test_block_device.tr_state_ns_tdp)
#else
#define IS_TDP() (false)
#endif

#if STORAGE_SUPPORT_STAGE_DURING_UDC
/* In normal mode, during UDC, every FS can stage, but can't commit. */
#define FS_NO_COMMITS_DURING_UDC() true
#else /* STORAGE_SUPPORT_STAGE_DURING_UDC */
/* In legacy mode, during UDC, all but TD can commit. Staging will panic. */
#define FS_NO_COMMITS_DURING_UDC() IS_TD()
#endif /* STORAGE_SUPPORT_STAGE_DURING_UDC */

TEST_F_SETUP(StorageTest) {
    fail_next_rpmb_writes(0, false);
    mock_error_report_clear();
    transaction_init(&_state->tr, *((struct fs**)GetParam()), true);
    _state->initial_super_block_version = _state->tr.fs->super_block_version;
}

TEST_F_TEARDOWN(StorageTest) {
    transaction_free(&_state->tr);
    clear_all_pending_superblock_writes();
}

TEST_F_SETUP(StorageUdcTest) {
    udc_test_set_up(_state, false);
}
TEST_F_TEARDOWN(StorageUdcTest) {
    udc_test_tear_down(_state);
}

TEST_F_SETUP(StorageUdcDataPartitionTest) {
    udc_test_set_up(_state, true);
}
TEST_F_TEARDOWN(StorageUdcDataPartitionTest) {
    udc_test_tear_down(_state);
}

TEST_P(StorageTest, FileCreate) {
    const char* filename = "FileCreate";
    struct storage_file_handle file;
    open_test_file(&_state->tr, &file, filename, FILE_OPEN_CREATE_EXCLUSIVE);
    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);
    file_close(&file);

    transaction_activate(&_state->tr);
    open_test_file(&_state->tr, &file, filename, FILE_OPEN_NO_CREATE);
    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);
    file_close(&file);

test_abort:;
}

TEST_P(StorageUdcDataPartitionTest, FileCreateUserdata) {
    const char* filename = "UdcDataPartitionFileCreate";
    struct storage_file_handle file;

    /* Try to create a file during the checkpoint. */
    open_test_file(&_state->tr, &file, filename, FILE_OPEN_CREATE_EXCLUSIVE);
    ASSERT_EQ(false, HasFatalFailure());
    file_close(&file);
    transaction_complete(&_state->tr);
    ASSERT_EQ(FS_NO_COMMITS_DURING_UDC(), _state->tr.failed);

    udc_test_fail_update(_state);
    ASSERT_EQ(false, HasFatalFailure());

    /* Superblock was never written and ns writes were rolled back, so the file
     * doesn't exist to be found. */
    if (FS_NO_COMMITS_DURING_UDC()) {
        open_test_file_etc(&_state->tr, &file, filename, FILE_OPEN_NO_CREATE,
                           FILE_OP_ERR_NOT_FOUND, false);
        ASSERT_EQ(false, HasFatalFailure());
    } else {
        open_test_file(&_state->tr, &file, filename, FILE_OPEN_NO_CREATE);
        ASSERT_EQ(false, HasFatalFailure());
        file_close(&file);
    }
    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);

test_abort:;
}

TEST_P(StorageUdcTest, FileCreate) {
    const char* filename = "UdcDedicatedPartitionFileCreate";
    struct storage_file_handle file;

    /* Try to create a file during the checkpoint. */
    open_test_file(&_state->tr, &file, filename, FILE_OPEN_CREATE_EXCLUSIVE);
    ASSERT_EQ(false, HasFatalFailure());
    file_close(&file);
    transaction_complete(&_state->tr);
    ASSERT_EQ(FS_NO_COMMITS_DURING_UDC(), _state->tr.failed);

    udc_test_fail_update(_state);
    ASSERT_EQ(false, HasFatalFailure());

    /* Superblock was never written, so the file is not found even though its
     * data is on the ns device. */
    if (FS_NO_COMMITS_DURING_UDC()) {
        open_test_file_etc(&_state->tr, &file, filename, FILE_OPEN_NO_CREATE,
                           FILE_OP_ERR_NOT_FOUND, false);
        ASSERT_EQ(false, HasFatalFailure());
    } else {
        open_test_file(&_state->tr, &file, filename, FILE_OPEN_NO_CREATE);
        ASSERT_EQ(false, HasFatalFailure());
        file_close(&file);
    }
    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);

test_abort:;
}

TEST_P(StorageTest, FailDataWrite) {
    fail_next_rpmb_writes(1, false);
    file_test(&_state->tr, __func__, FILE_OPEN_CREATE_EXCLUSIVE, 1, 0, 0, false,
              0);

    /* force data block to be written */
    block_cache_clean_transaction(&_state->tr);
    if (!IS_TP()) {
        /* only superblock write should fail for TD */
        transaction_complete(&_state->tr);
        ASSERT_NE(NULL, _state->tr.fs->initial_super_block_tr);
        ASSERT_NE(_state->tr.fs->super_block_version,
                  _state->tr.fs->written_super_block_version);
    }
    ASSERT_EQ(true, _state->tr.failed);
    transaction_activate(&_state->tr);

    /* did we recover? */
    file_test(&_state->tr, __func__, FILE_OPEN_CREATE_EXCLUSIVE, 1, 0, 0, false,
              0);
    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);

    if (!IS_TP()) {
        /* assert that we have overwritten the superblock */
        ASSERT_NE(_state->initial_super_block_version,
                  _state->tr.fs->super_block_version);
    }

test_abort:;
}

TEST_P(StorageTest, FailDataWriteFullCache) {
    fail_next_rpmb_writes(1, false);
    file_test(&_state->tr, __func__, FILE_OPEN_CREATE_EXCLUSIVE,
              BLOCK_CACHE_SIZE + 1, 0, 0, false, 0);
    /*
     * We have queued more data than can fit in cache, we have to start flushing
     * now. For TP this will immediately fail.
     */

    if (!IS_TP()) {
        /* only superblock write should fail for TD */
        transaction_complete(&_state->tr);
        ASSERT_NE(NULL, _state->tr.fs->initial_super_block_tr);
        ASSERT_NE(_state->tr.fs->super_block_version,
                  _state->tr.fs->written_super_block_version);
    }
    ASSERT_EQ(true, _state->tr.failed);
    transaction_activate(&_state->tr);

    /* did we recover? */
    file_test(&_state->tr, __func__, FILE_OPEN_CREATE_EXCLUSIVE,
              BLOCK_CACHE_SIZE + 1, 0, 0, false, 0);
    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);

    if (!IS_TP()) {
        /* assert that we have overwritten the superblock */
        ASSERT_NE(_state->initial_super_block_version,
                  _state->tr.fs->super_block_version);
    }

test_abort:;
}

TEST_P(StorageUdcTest, FailDataWriteFullCache) {
    /* Overflow the cache. */
    file_test(&_state->tr, __func__, FILE_OPEN_CREATE_EXCLUSIVE,
              BLOCK_CACHE_SIZE + 1, 0, 0, false, 0);
    /* Dirty blocks flushed successfully. */
    ASSERT_EQ(false, _state->tr.failed);
    /* Can't write superblock for TD during UDC. */
    transaction_complete(&_state->tr);
    ASSERT_EQ(FS_NO_COMMITS_DURING_UDC(), _state->tr.failed);

    udc_test_fail_update(_state);
    ASSERT_EQ(false, HasFatalFailure());

    /* File doesn't exist on TD. */
    enum file_create_mode mode = FS_NO_COMMITS_DURING_UDC()
                                         ? FILE_OPEN_CREATE_EXCLUSIVE
                                         : FILE_OPEN_NO_CREATE;
    file_test(&_state->tr, __func__, mode, BLOCK_CACHE_SIZE + 1, 0, 0, true, 0);
    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);

test_abort:;
}

TEST_P(StorageTest, FailDataWriteWithCounterIncrement) {
    fail_next_rpmb_writes(1, true);
    file_test(&_state->tr, __func__, FILE_OPEN_CREATE_EXCLUSIVE, 1, 0, 0, false,
              0);

    /* force data block to be written */
    block_cache_clean_transaction(&_state->tr);
    if (!IS_TP()) {
        /* only superblock write should fail for TD */
        transaction_complete(&_state->tr);
    }
    ASSERT_EQ(true, _state->tr.failed);
    ASSERT_NE(NULL, _state->tr.fs->initial_super_block_tr);
    ASSERT_NE(_state->tr.fs->super_block_version,
              _state->tr.fs->written_super_block_version);
    expect_errors(TRUSTY_STORAGE_ERROR_RPMB_COUNTER_MISMATCH_RECOVERED, 1);
    transaction_activate(&_state->tr);

    /* did we recover? */
    file_test(&_state->tr, __func__, FILE_OPEN_CREATE_EXCLUSIVE, 1, 0, 0, false,
              0);

    block_cache_clean_transaction(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);
    /* assert that we have overwritten the superblock */
    ASSERT_NE(_state->initial_super_block_version,
              _state->tr.fs->super_block_version);

    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);

test_abort:;
}

TEST_P(StorageTest, FailDataWriteFullCacheWithIncrement) {
    fail_next_rpmb_writes(1, true);
    file_test(&_state->tr, __func__, FILE_OPEN_CREATE_EXCLUSIVE,
              BLOCK_CACHE_SIZE + 1, 0, 0, false, 0);
    /*
     * We have queued more data than can fit in cache, we have to start flushing
     * now. For TP this will immediately fail.
     */

    if (!IS_TP()) {
        /* only superblock write should fail for TD */
        transaction_complete(&_state->tr);
    }
    ASSERT_EQ(true, _state->tr.failed);
    ASSERT_NE(NULL, _state->tr.fs->initial_super_block_tr);
    ASSERT_NE(_state->tr.fs->super_block_version,
              _state->tr.fs->written_super_block_version);
    expect_errors(TRUSTY_STORAGE_ERROR_RPMB_COUNTER_MISMATCH_RECOVERED, 1);
    transaction_activate(&_state->tr);

    /* did we recover? */
    file_test(&_state->tr, __func__, FILE_OPEN_CREATE_EXCLUSIVE,
              BLOCK_CACHE_SIZE + 1, 0, 0, false, 0);
    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);

    /* assert that we have overwritten the superblock */
    ASSERT_NE(_state->initial_super_block_version,
              _state->tr.fs->super_block_version);

test_abort:;
}

/*
 * Test that we don't crash the storage process if we fail to verify an RPMB
 * write. This verify failure can occur if the storageproxy has shut down
 * because a reboot is in progress, so we don't want to take down the entire
 * device just because this happens.
 */
TEST_P(StorageTest, FailRpmbVerify) {
    file_test(&_state->tr, "FailRpmbVerifyValidFile",
              FILE_OPEN_CREATE_EXCLUSIVE, 1, 0, 0, false, 0);
    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);
    transaction_activate(&_state->tr);

    fail_next_rpmb_writes(1, true);
    file_test(&_state->tr, __func__, FILE_OPEN_CREATE_EXCLUSIVE, 1, 0, 0, false,
              0);

    /* force data block to be written */
    block_cache_clean_transaction(&_state->tr);
    if (!IS_TP()) {
        /* only superblock write should fail for TD */
        transaction_complete(&_state->tr);
    }
    ASSERT_EQ(true, _state->tr.failed);
    ASSERT_NE(NULL, _state->tr.fs->initial_super_block_tr);
    ASSERT_NE(_state->tr.fs->super_block_version,
              _state->tr.fs->written_super_block_version);
    expect_errors(TRUSTY_STORAGE_ERROR_RPMB_COUNTER_MISMATCH_RECOVERED, 1);
    transaction_activate(&_state->tr);

    /* Fail the verification that we actually performed the RPMB write */
    fail_next_rpmb_reads(1);
    file_test(&_state->tr, __func__, FILE_OPEN_CREATE_EXCLUSIVE, 1, 0, 0, false,
              0);

    /* Write will fail; first_write_complete is false and verification fails */
    block_cache_clean_transaction(&_state->tr);
    if (!IS_TP()) {
        /* only superblock write should fail for TD */
        transaction_complete(&_state->tr);
    }
    ASSERT_EQ(true, _state->tr.failed);
    transaction_activate(&_state->tr);

    /* All RPMB access should now fail */
    file_test(&_state->tr, __func__, FILE_OPEN_CREATE_EXCLUSIVE, 1, 0, 0, false,
              0);
    transaction_complete(&_state->tr);
    ASSERT_EQ(true, _state->tr.failed);

    /*
     * de-initialize and re-initialize the block device to clear the
     * verify_failed flag from the rpmb state.
     */
    transaction_free(&_state->tr);
    remount_filesystems();
    ASSERT_EQ(false, HasFatalFailure());
    transaction_init(&_state->tr, *((struct fs**)GetParam()), true);

    /* Everything should work now */
    file_test(&_state->tr, "FailRpmbVerifyValidFile", FILE_OPEN_NO_CREATE, 1, 0,
              0, true, 0);
    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);

test_abort:;
}

TEST_P(StorageTest, FailedSpecialTransactionWithCommitWrites) {
    /* Create a transaction with some changes. Make RPMB writes fail. */
    fail_next_rpmb_writes(1, true);
    file_test(&_state->tr, __func__, FILE_OPEN_CREATE_EXCLUSIVE, 1, 0, 0, false,
              0);

    /* Try to commit the transaction while RPMB writes are failing.
     * The failed RPMB write leaves the RPMB in unknown state (b/c the rpmb
     * device has commit_failed_writes set), so an initial_super_block_tr is
     * created for this filesystem. */
    transaction_complete(&_state->tr);
    ASSERT_EQ(true, _state->tr.failed);
    ASSERT_NE(NULL, _state->tr.fs->initial_super_block_tr);
    ASSERT_EQ(false, _state->tr.fs->initial_super_block_tr->failed);
    ASSERT_NE(_state->tr.fs->super_block_version,
              _state->tr.fs->written_super_block_version);
    expect_errors(TRUSTY_STORAGE_ERROR_RPMB_COUNTER_MISMATCH_RECOVERED, 1);

    /* Reactivate transaction. RPMB writes are still broken. */
    transaction_activate(&_state->tr);
    fail_next_rpmb_writes(1, true);
    file_test(&_state->tr, __func__, FILE_OPEN_CREATE_EXCLUSIVE, 1, 0, 0, false,
              0);

    /* initial_super_block_tr exists, so it has to be committed before the
     * current transaction. That commit fails because its RPMB write fails,
     * leaving the filesystem in unknown state (again b/c the rpmb device has
     * commit_failed_writes set). */
    block_cache_clean_transaction(&_state->tr);
    ASSERT_EQ(true, _state->tr.failed);
    ASSERT_NE(NULL, _state->tr.fs->initial_super_block_tr);
    /* initial_super_block_tr failed, but
     * transaction_initial_super_block_complete reinitializes it. */
    EXPECT_EQ(false, _state->tr.fs->initial_super_block_tr->failed);

    /* Reactivate transaction again. RPMB writes work now. */
    transaction_activate(&_state->tr);
    file_test(&_state->tr, __func__, FILE_OPEN_CREATE_EXCLUSIVE, 1, 0, 0, false,
              0);

    /* initial_super_block_tr exists, so it has to be committed before the
     * current transaction. Both transactions succeed. */
    block_cache_clean_transaction(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);
    EXPECT_EQ(NULL, _state->tr.fs->initial_super_block_tr);
    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);
    ASSERT_EQ(NULL, _state->tr.fs->initial_super_block_tr);

test_abort:;
    if (!_state->tr.failed) {
        transaction_fail(&_state->tr);
    }
}

TEST(StorageTest, FlushFailingSpecialTransaction) {
    struct transaction td_tr;
    struct transaction tp_tr;
    transaction_init(&tp_tr, &test_block_device.tr_state_rpmb, true);
    int tp_initial_super_block_version = tp_tr.fs->super_block_version;

    mock_error_report_clear();

    fail_next_rpmb_writes(1, true);
    file_test(&tp_tr, __func__, FILE_OPEN_CREATE_EXCLUSIVE, 1, 0, 0, false, 0);

    /* force data block to be written */
    block_cache_clean_transaction(&tp_tr);
    ASSERT_EQ(true, tp_tr.failed);
    ASSERT_NE(NULL, tp_tr.fs->initial_super_block_tr);
    ASSERT_NE(tp_tr.fs->super_block_version,
              tp_tr.fs->written_super_block_version);
    expect_errors(TRUSTY_STORAGE_ERROR_RPMB_COUNTER_MISMATCH_RECOVERED, 1);
    transaction_activate(&tp_tr);

    /*
     * At this point there is a resync superblock write queueud up for each
     * FS
     */

    fail_next_rpmb_writes(1, false);
    transaction_init(&td_tr, &test_block_device.tr_state_ns, true);
    file_test(&td_tr, "FlushFailingSpecialTransaction_td",
              FILE_OPEN_CREATE_EXCLUSIVE, BLOCK_CACHE_SIZE, 0, 0, false, 0);
    block_cache_clean_transaction(&td_tr);
    /*
     * This transaction will fail because we couldn't write the superblock to
     * disk
     */
    ASSERT_EQ(true, td_tr.failed);
    transaction_activate(&td_tr);

    file_test(&td_tr, "FlushFailingSpecialTransaction_td",
              FILE_OPEN_CREATE_EXCLUSIVE, BLOCK_CACHE_SIZE, 0, 0, false, 0);
    block_cache_clean_transaction(&td_tr);
    ASSERT_EQ(false, td_tr.failed);
    transaction_complete(&td_tr);
    ASSERT_EQ(false, td_tr.failed);
    transaction_activate(&td_tr);

    /* TD resync is done, TP is pending */
    ASSERT_EQ(NULL, td_tr.fs->initial_super_block_tr);
    ASSERT_NE(NULL, tp_tr.fs->initial_super_block_tr);

    /* Fill the cache up */
    file_test(&td_tr, "FlushFailingSpecialTransaction_td", FILE_OPEN_CREATE,
              BLOCK_CACHE_SIZE + 1, 0, 0, false, 0);
    ASSERT_EQ(false, td_tr.failed);
    block_cache_clean_transaction(&td_tr);
    ASSERT_EQ(false, td_tr.failed);
    ASSERT_NE(NULL, tp_tr.fs->initial_super_block_tr);

    /* did we recover? */
    file_test(&tp_tr, __func__, FILE_OPEN_CREATE_EXCLUSIVE, 1, 0, 0, false, 0);

    block_cache_clean_transaction(&tp_tr);
    ASSERT_EQ(false, tp_tr.failed);
    /* assert that we have overwritten the superblock */
    ASSERT_NE(tp_initial_super_block_version, tp_tr.fs->super_block_version);

    transaction_complete(&tp_tr);
    ASSERT_EQ(false, tp_tr.failed);

test_abort:;
    if (!tp_tr.failed) {
        transaction_fail(&tp_tr);
    }
    if (!td_tr.failed) {
        transaction_fail(&td_tr);
    }
    transaction_free(&tp_tr);
    transaction_free(&td_tr);
    clear_all_pending_superblock_writes();
}

static const struct storage_op_flags storage_op_flags_no_commit = {
        .allow_repaired = false,
        .complete_transaction = false,
        .update_checkpoint = false,
        .stage_if_checkpoint = false,
};
static const struct storage_op_flags storage_op_flags_commit = {
        .allow_repaired = false,
        .complete_transaction = true,
        .update_checkpoint = false,
        .stage_if_checkpoint = false,
};

struct list_iter {
    const char* names_read[255];
    size_t names_read_count;
    size_t names_read_capacity;
    enum storage_file_list_flag curr_flags;
};

static bool list_iter_can_record(void* iter_data, size_t max_path_len) {
    struct list_iter* iter = iter_data;
    return iter->names_read_count < countof(iter->names_read);
}

static void list_iter_record(void* iter_data,
                             enum storage_file_list_flag flags,
                             const char* path,
                             size_t path_len) {
    struct list_iter* iter = iter_data;
    iter->curr_flags = flags;
    if (flags == STORAGE_FILE_LIST_END) {
        return;
    }
    iter->names_read[iter->names_read_count] = strndup(path, path_len);
    iter->names_read_count++;
}

static bool list_iter_found(struct list_iter* iter, const char* path) {
    for (size_t i = 0; i < iter->names_read_count; ++i) {
        if (strcmp(iter->names_read[i], path) == 0) {
            return true;
        }
    }
    return false;
}

static void list_iter_destroy(struct list_iter* iter) {
    if (iter->names_read_count > 0) {
        for (size_t i = 0; i < iter->names_read_count; ++i) {
            free((void*)iter->names_read[i]);
        }
    }
}

TEST_P(StorageTest, MaxLengthPathExistenceDoesNotCrash) {
#define UUID_HEXDUMP \
    "00000000"       \
    "0000"           \
    "0000"           \
    "0000"           \
    "000000000000"

#if TRUSTY_SHIPPING_API_LEVEL >= 202604
/* ID for TD: `T`ransient / tamper-`d`etect + after `u`serdata */
#define FS_ID "T/du/"
/* Client ID is the kind + a hex-dump of the UUID. */
#define CLIENT_ID "0000000000000001" UUID_HEXDUMP "/"
#else
/* TD isn't isolated on pre-202604 devices. */
#define FS_ID ""
/* Client ID is just the UUID hex-dump. */
#define CLIENT_ID UUID_HEXDUMP "/"
#endif

    struct trusty_peer_id_uuid client =
            TRUSTY_PEER_ID_UUID_VALUE(UUID_INITIAL_VALUE(client.id));
    const struct trusty_peer_id* clientp =
            (const struct trusty_peer_id*)&client;
    const char fname[] = "MaxLengthPathExistenceDoesNotCrash_Open";
    const size_t fname_len = strlen(fname);
    const char fname2[] = "MaxLengthPathExistenceDoesNotCrash_Move";
    const size_t fname2_len = strlen(fname2);
    const char prefix[] = FS_ID CLIENT_ID "MaxLengthPathExistenceDoesNotCrash_";
    size_t prefix_len = sizeof(prefix) - 1;

    struct storage_client_session ss;
    struct storage_file_handle long_file;
    uint32_t file;
    enum storage_err err;

    size_t file_entry_header_size = 64; /* from file.c */
    size_t max_path_size =
            _state->tr.fs->dev->block_size - file_entry_header_size;
    char* long_path = calloc(1, max_path_size + 1);
    ASSERT_NE(NULL, long_path);
    ASSERT_GT(max_path_size, sizeof(prefix) + 1);
    strncpy(long_path, prefix, sizeof(prefix));
    memset(long_path + prefix_len, 'a', max_path_size - prefix_len - 1);
    long_path[max_path_size - 1] = 'b';
    long_path[max_path_size] = '\0';
    ASSERT_EQ(strlen(long_path), max_path_size);
    const char* fname_long = long_path + countof(FS_ID) + countof(CLIENT_ID);

    /*
     * File path with length = max_path_size is one byte too long, so trying to
     * create it fails.
     */
    open_test_file_etc(&_state->tr, &long_file, long_path,
                       FILE_OPEN_CREATE_EXCLUSIVE, FILE_OP_ERR_INVALID_PATH,
                       false);

    /*
     * Shave one byte off the path length to make it the max length the block
     * device supports.
     */
    long_path[max_path_size - 1] = '\0';
    ASSERT_EQ(strlen(long_path), max_path_size - 1);

    /*
     * We can create a file with a path this long, even if it's longer than
     * client.h supports.
     */
    open_test_file(&_state->tr, &long_file, long_path,
                   FILE_OPEN_CREATE_EXCLUSIVE);
    EXPECT_EQ(false, HasFatalFailure());
    file_close(&long_file);
    transaction_complete(&_state->tr);
    EXPECT_EQ(false, _state->tr.failed);

    EXPECT_EQ(fs_check_full(_state->tr.fs), FS_CHECK_NO_ERROR);

    /*
     * Even with that max-length path existing, the client operations on other
     * files function correctly.
     */
    err = storage_client_session_init(&ss, _state->tr.fs, clientp,
                                      sizeof(client),
                                      _state->tr.fs->primary_reqs);
    EXPECT_EQ(STORAGE_NO_ERROR, err);

    err = storage_file_open(&ss, fname, fname_len, FILE_OPEN_CREATE_EXCLUSIVE,
                            /* truncate= */ false, storage_op_flags_commit,
                            &file);
    EXPECT_EQ(STORAGE_NO_ERROR, err);

    err = storage_file_move(
            &ss, file, /* src_already_open= */ true, fname, fname_len, fname2,
            fname2_len, FILE_OPEN_CREATE_EXCLUSIVE, storage_op_flags_commit);
    EXPECT_EQ(STORAGE_NO_ERROR, err);

    err = storage_file_close(&ss, file, storage_op_flags_commit);
    EXPECT_EQ(STORAGE_NO_ERROR, err);

    /*
     * If the max-length path is greater than client.h supports, we'll skip over
     * it during iteration, but its presence doesn't prevent us from listing
     * other files.
     *
     * If _state->tr.fs isn't TD, we'll always skip it, even if it has a
     * length that client.h supports.
     */
    struct list_iter iter = {
            .names_read_count = 0,
            .curr_flags = STORAGE_FILE_LIST_START,
    };
    err = storage_file_list(&ss, countof(iter.names_read), iter.curr_flags,
                            NULL, 0, storage_op_flags_no_commit,
                            list_iter_can_record, list_iter_record, &iter);
    EXPECT_EQ(STORAGE_NO_ERROR, err);
    EXPECT_EQ(true, list_iter_found(&iter, fname2));
    EXPECT_EQ((strlen(fname_long) <= FS_CLIENT_PATH_MAX_LEN &&
               storage_fs_reqs_equal(_state->tr.fs->primary_reqs,
                                     storage_filesystem_type_reqs(STORAGE_TD))),
              list_iter_found(&iter, fname_long));
    list_iter_destroy(&iter);

    err = storage_file_delete(&ss, fname2, fname2_len, storage_op_flags_commit);
    EXPECT_EQ(STORAGE_NO_ERROR, err);

    storage_client_session_destroy(&ss);

    /* Delete the long file. */
    transaction_activate(&_state->tr);
    enum file_op_result res = file_delete(&_state->tr, long_path, false);
    EXPECT_EQ(FILE_OP_SUCCESS, res);
    transaction_complete(&_state->tr);
    EXPECT_EQ(false, _state->tr.failed);

test_abort:;
    free(long_path);
}

/* Storage tests for filesystems with non-RPMB backing file */

TEST_P(StorageTest, DesyncBackingFile) {
    struct storage_file_handle file;
    bool allow_repaired = false;
    struct fs* fs = _state->tr.fs;

    if (IS_TP()) {
        transaction_fail(&_state->tr);
        trusty_unittest_printf(
                "- FS does not have separate backing storage\n");
        GTEST_SKIP();
    }

#if !STORAGE_TDP_RECOVERY_CHECKPOINT_RESTORE_ALLOWED
    if (IS_TDP()) {
        transaction_fail(&_state->tr);
        trusty_unittest_printf(
                "- FS is not configured to auto-repair\n");
        GTEST_SKIP();
    }
#endif

    /* ensure a file is only in the checkpoint */
    file_test(&_state->tr, "checkpoint_only", FILE_OPEN_CREATE, 1, 0, 0, false,
              1);
    transaction_complete_update_checkpoint(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);
    transaction_activate(&_state->tr);
    file_delete(&_state->tr, "checkpoint_only", false);
    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);
    transaction_activate(&_state->tr);

    ignore_next_ns_writes(INT_MAX);
    file_test(&_state->tr, __func__, FILE_OPEN_CREATE_EXCLUSIVE, 1, 0, 0, false,
              0);

    /* force data block to be written */
    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);
    ignore_next_ns_writes(0);
    transaction_free(&_state->tr);

    remount_filesystems();
    ASSERT_EQ(false, HasFatalFailure());
    transaction_init(&_state->tr, fs, true);
    _state->initial_super_block_version = _state->tr.fs->super_block_version;

    if (IS_TDP()) {
        /*
         * FS has been repaired, we shouldn't be able to create a file without
         * acknowledging this
         */
        open_test_file_etc(&_state->tr, &file, __func__,
                           FILE_OPEN_CREATE_EXCLUSIVE, FILE_OP_ERR_FS_REPAIRED,
                           allow_repaired);

        allow_repaired = true;

        /* check the checkpoint file (must allow repair) */
        file_test_etc(&_state->tr, false, allow_repaired, "checkpoint_only",
                      FILE_OPEN_NO_CREATE, NULL, FILE_OPEN_NO_CREATE, 0, 1, 0,
                      true, 1);
    }

    file_test_etc(&_state->tr, false, allow_repaired, __func__,
                  FILE_OPEN_CREATE_EXCLUSIVE, NULL, FILE_OPEN_NO_CREATE, 1, 0,
                  0, true, 0);
    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);

    /* assert that we have overwritten the superblock */
    ASSERT_NE(_state->initial_super_block_version,
              _state->tr.fs->super_block_version);

test_abort:;
    reset_repaired_flag(&_state->tr);
}

TEST_P(StorageTest, CorruptFileInfo) {
    struct storage_file_handle file;
    bool allow_repaired = false;
    struct fs* fs = _state->tr.fs;

    if (IS_TP()) {
        transaction_fail(&_state->tr);
        trusty_unittest_printf(
                "- FS does not have separate backing storage\n");
        GTEST_SKIP();
    }

#if !STORAGE_TDP_RECOVERY_CHECKPOINT_RESTORE_ALLOWED
    if (IS_TDP()) {
        transaction_fail(&_state->tr);
        trusty_unittest_printf(
                "- FS is not configured to auto-repair\n");
        GTEST_SKIP();
    }
#endif

    /* ensure a file is only in the checkpoint */
    file_test(&_state->tr, "checkpoint_only", FILE_OPEN_CREATE, 1, 0, 0, false,
              1);
    ASSERT_EQ(false, _state->tr.failed);
    transaction_complete_update_checkpoint(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);
    transaction_activate(&_state->tr);
    file_delete(&_state->tr, "checkpoint_only", false);
    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);
    transaction_activate(&_state->tr);

    ASSERT_EQ(false, _state->tr.fs->main_repaired);

    file_test(&_state->tr, "source", FILE_OPEN_CREATE_EXCLUSIVE, 1, 0, 0, false,
              0);
    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);
    transaction_activate(&_state->tr);

    open_test_file(&_state->tr, &file, "source", FILE_OPEN_NO_CREATE);
    file_move(&_state->tr, &file, "corrupted_dest", FILE_OPEN_CREATE_EXCLUSIVE,
              false);
    ignore_next_ns_writes(1);
    block_cache_clean_transaction(&_state->tr);
    file_close(&file);
    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);
    ASSERT_EQ(false, _state->tr.fs->main_repaired);
    transaction_free(&_state->tr);

    /* remount the filesystem to clear the block cache */
    remount_filesystems();
    ASSERT_EQ(false, HasFatalFailure());
    transaction_init(&_state->tr, fs, true);
    _state->initial_super_block_version = _state->tr.fs->super_block_version;

    open_test_file_etc(&_state->tr, &file, "corrupted_dest",
                       FILE_OPEN_NO_CREATE, FILE_OP_ERR_FAILED, false);
    ASSERT_EQ(true, _state->tr.failed);
    ASSERT_EQ(true, fs->needs_full_scan);
    transaction_free(&_state->tr);

    remount_filesystems();
    ASSERT_EQ(false, HasFatalFailure());
    transaction_init(&_state->tr, fs, true);
    _state->initial_super_block_version = _state->tr.fs->super_block_version;

    /* TDP should restore to checkpoint and recover */
    ASSERT_EQ(IS_TDP(), !fs->needs_full_scan);

    if (IS_TDP()) {
        /*
         * FS has been repaired, we shouldn't be able to create a file without
         * acknowledging this
         */
        open_test_file_etc(&_state->tr, &file, __func__,
                           FILE_OPEN_CREATE_EXCLUSIVE, FILE_OP_ERR_FS_REPAIRED,
                           allow_repaired);

        allow_repaired = true;

        /* check the checkpoint file (must allow repair) */
        file_test_etc(&_state->tr, false, allow_repaired, "checkpoint_only",
                      FILE_OPEN_NO_CREATE, NULL, FILE_OPEN_NO_CREATE, 0, 1, 0,
                      true, 1);
        ASSERT_EQ(false, HasFatalFailure());
    }

    file_test_etc(&_state->tr, false, allow_repaired, __func__,
                  FILE_OPEN_CREATE_EXCLUSIVE, NULL, FILE_OPEN_NO_CREATE, 1, 0,
                  0, false, 0);
    ASSERT_EQ(false, HasFatalFailure());
    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);

test_abort:;
    reset_repaired_flag(&_state->tr);
}

TEST_P(StorageUdcTest, CommitFails) {
    const char* normal_file = "UdcCommitFails";
    struct storage_file_handle file;

    /* Can't commit during checkpointing. */
    open_test_file(&_state->tr, &file, normal_file, FILE_OPEN_CREATE_EXCLUSIVE);
    ASSERT_EQ(false, HasFatalFailure());
    file_close(&file);
    transaction_complete(&_state->tr);
    EXPECT_EQ(FS_NO_COMMITS_DURING_UDC(), _state->tr.failed);

    /* Commit staged changes, but none should exist. */
    udc_test_complete_update(_state);
    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);

    /* File was never written. */
    transaction_activate(&_state->tr);
    if (FS_NO_COMMITS_DURING_UDC()) {
        open_test_file_etc(&_state->tr, &file, normal_file, FILE_OPEN_NO_CREATE,
                           FILE_OP_ERR_NOT_FOUND, false);
        ASSERT_EQ(false, HasFatalFailure());
    } else {
        open_test_file(&_state->tr, &file, normal_file, FILE_OPEN_NO_CREATE);
        ASSERT_EQ(false, HasFatalFailure());
        file_close(&file);
    }
    transaction_complete(&_state->tr);
    EXPECT_EQ(false, _state->tr.failed);

    /* Reinit fs to clear changes that only exist in-memory. */
    transaction_free(&_state->tr);
    remount_filesystems();
    ASSERT_EQ(false, HasFatalFailure());

    /* File was never written. */
    transaction_init(&_state->tr, *((struct fs**)GetParam()), true);
    if (FS_NO_COMMITS_DURING_UDC()) {
        open_test_file_etc(&_state->tr, &file, normal_file, FILE_OPEN_NO_CREATE,
                           FILE_OP_ERR_NOT_FOUND, false);
        ASSERT_EQ(false, HasFatalFailure());
    } else {
        open_test_file(&_state->tr, &file, normal_file, FILE_OPEN_NO_CREATE);
        ASSERT_EQ(false, HasFatalFailure());
        file_close(&file);
        enum file_op_result res = file_delete(&_state->tr, normal_file, false);
        EXPECT_EQ(FILE_OP_SUCCESS, res);
    }
    transaction_complete(&_state->tr);
    EXPECT_EQ(false, _state->tr.failed);

test_abort:;
}

/*
 * Test fixture for checking isolation between different client filesystems that
 * are backed by the same struct fs.
 */
struct StorageIsolationTest {
    struct storage_fs_reqs primary_fs_reqs;
    struct storage_fs_reqs secondary_fs_reqs;
    struct fs* primary_fs;
    struct fs* secondary_fs;
};
typedef struct StorageIsolationTest StorageIsolationTest_t;

TEST_F_SETUP(StorageIsolationTest) {
    _state->primary_fs_reqs = storage_filesystem_type_reqs(STORAGE_TP);
    _state->secondary_fs_reqs = storage_filesystem_type_reqs(STORAGE_TDEA);

    _state->primary_fs =
            block_device_tipc_get_fs(&test_block_device, STORAGE_TP);
    _state->secondary_fs =
            block_device_tipc_get_fs(&test_block_device, STORAGE_TDEA);

    if (!storage_fs_reqs_equal(_state->primary_fs_reqs,
                               _state->primary_fs->primary_reqs)) {
        trusty_unittest_printf(
                "- In the host test configuration, TP is not the primary "
                "filesystem for its backing struct fs.\n");
        GTEST_SKIP();
    }

    if (storage_fs_reqs_equal(_state->secondary_fs_reqs,
                              _state->secondary_fs->primary_reqs)) {
        trusty_unittest_printf(
                "- In the host test configuration, TDEA is not the secondary "
                "filesystem for its backing struct fs.\n");
        GTEST_SKIP();
    }

    /*
     * Note: The test is currently validating the fairly obvious fact that
     * filesystems are not isolated when they're backed by the same struct fs,
     * but that will change once FS isolation is implemented.
     */
    if (_state->primary_fs != _state->secondary_fs) {
        trusty_unittest_printf(
                "- Host test has separate backing storage for TP and TDEA.\n");
        GTEST_SKIP();
    }

test_abort:;
}
TEST_F_TEARDOWN(StorageIsolationTest) {}

static const struct trusty_peer_id_uuid client_uuid =
        TRUSTY_PEER_ID_UUID_VALUE(UUID_INITIAL_VALUE(client.id));
static const struct trusty_peer_id* client_uuid_ptr =
        (const struct trusty_peer_id*)&client_uuid;

/**
 * init_legacy_primary_session - Initialize a session for a primary filesystem.
 *
 * Init a legacy (TIPC) session for a client-facing filesystem that is the
 * "primary" among all the client-facing filesystems that use the same backing
 * struct fs in the block_device_tipc.
 *
 * @test:            The test fixture.
 * @ss:              The session to initialize.
 */
static enum storage_err init_legacy_primary_session(
        struct StorageIsolationTest* test,
        struct storage_client_session* ss) {
    return storage_client_session_init_legacy(
            ss, test->primary_fs, client_uuid_ptr, sizeof(client_uuid),
            test->primary_fs_reqs);
}

/**
 * init_legacy_secondary_session - Initialize a session for a secondary
 * filesystem.
 *
 * Init a legacy (TIPC) session for a client-facing filesystem that is one of
 * the "secondaries" for its backing struct fs.
 *
 * @test:            The test fixture.
 * @ss:              The session to initialize.
 */
static enum storage_err init_legacy_secondary_session(
        struct StorageIsolationTest* test,
        struct storage_client_session* ss) {
    return storage_client_session_init_legacy(
            ss, test->secondary_fs, client_uuid_ptr, sizeof(client_uuid),
            test->secondary_fs_reqs);
}

/**
 * init_primary_session - Initialize a session for a primary filesystem.
 *
 * Init a session for a client-facing filesystem that is the "primary" among all
 * the client-facing filesystems that use the same backing struct fs in the
 * block_device_tipc.
 *
 * @test:            The test fixture.
 * @ss:              The session to initialize.
 */
static enum storage_err init_primary_session(
        struct StorageIsolationTest* test,
        struct storage_client_session* ss) {
    return storage_client_session_init(ss, test->primary_fs, client_uuid_ptr,
                                       sizeof(client_uuid),
                                       test->primary_fs_reqs);
}

/**
 * init_secondary_session - Initialize a session for a secondary filesystem.
 *
 * Init a session for a client-facing filesystem that is one of the
 * "secondaries" for its backing struct fs.
 *
 * @test:            The test fixture.
 * @ss:              The session to initialize.
 */
static enum storage_err init_secondary_session(
        struct StorageIsolationTest* test,
        struct storage_client_session* ss) {
    return storage_client_session_init(ss, test->secondary_fs, client_uuid_ptr,
                                       sizeof(client_uuid),
                                       test->secondary_fs_reqs);
}

/**
 * test_isolation - Test isolation between two client-facing filesystems that
 *                  use the same backing struct fs.
 *
 * @state:                       The fixture for this test.
 * @filename:                    The name of the file to test isolation with.
 * @init_session_for_create:     Function to initialize a session for creating
 *                               the file.
 * @init_session_for_access:     Function to initialize a session for accessing
 *                               (deleting) the file.
 * @sessions_should_be_isolated: Whether the sessions should be isolated.
 *
 * @init_session_for_create and @init_session_for_access are function pointers
 * (instead of sessions) so that test_isolation() can manage the sessions it
 * uses like the other tests in this file do, including by calling them multiple
 * times to initialize multiple sessions. This also mimics the way clients
 * are likely to use the Storage TA.
 */
void test_isolation(struct StorageIsolationTest* state,
                    const char* filename,
                    enum storage_err (*init_session_for_create)(
                            struct StorageIsolationTest* test,
                            struct storage_client_session* ss),
                    enum storage_err (*init_session_for_access)(
                            struct StorageIsolationTest* test,
                            struct storage_client_session* ss),
                    bool sessions_should_be_isolated) {
    size_t filename_len = strlen(filename);

    struct storage_client_session ss;
    uint32_t handle;
    enum storage_err result;

    /* Create file through the for-create session. */
    result = init_session_for_create(state, &ss);
    EXPECT_EQ(STORAGE_NO_ERROR, result);
    result = storage_file_open(&ss, filename, filename_len, FILE_OPEN_CREATE,
                               /* truncate= */ false, storage_op_flags_commit,
                               &handle);
    EXPECT_EQ(STORAGE_NO_ERROR, result);
    result = storage_file_close(&ss, handle, storage_op_flags_commit);
    EXPECT_EQ(STORAGE_NO_ERROR, result);
    storage_client_session_destroy(&ss);

    /* Try to delete the same file through the for-access session. */
    result = init_session_for_access(state, &ss);
    EXPECT_EQ(STORAGE_NO_ERROR, result);
    result = storage_file_delete(&ss, filename, filename_len,
                                 storage_op_flags_commit);
    if (sessions_should_be_isolated) {
        EXPECT_EQ(STORAGE_ERR_NOT_FOUND, result);
    } else {
        EXPECT_EQ(STORAGE_NO_ERROR, result);
    }
    storage_client_session_destroy(&ss);

    /*
     * Check the file via a session like the original for-create session.
     * If there's no isolation, this session should observe the deletion.
     * If there was isolation, the file will still be there to clean up.
     */
    result = init_session_for_create(state, &ss);
    EXPECT_EQ(STORAGE_NO_ERROR, result);
    result = storage_file_delete(&ss, filename, filename_len,
                                 storage_op_flags_commit);
    if (sessions_should_be_isolated) {
        EXPECT_EQ(STORAGE_NO_ERROR, result);
    } else {
        EXPECT_EQ(STORAGE_ERR_NOT_FOUND, result);
    }
    storage_client_session_destroy(&ss);
}

TEST_F(StorageIsolationTest, RegularIsolated) {
    const char* filename = "regular_isolated_test";
    /*
     * Because the file is created through the a session on the primary
     * filesystem, but accessed through a session on the secondary filesystem,
     * the client-requested requirements don't match and the file won't be
     * found, regardless of the device's shipping API level.
     *
     * This can't break pre-202604 API level devices because previous versions
     * only supported legacy (tipc) sessions. Their files will still be
     * accessible through the same ports as before.
     */
    bool sessions_should_be_isolated = true;

#if TRUSTY_API_LEVEL < 202604
    trusty_unittest_printf(
            "- Non-legacy sessions are not guaranteed to be supported at API "
            "level %d (need 202604 or higher).\n",
            TRUSTY_API_LEVEL);
    GTEST_SKIP();

test_abort:;
#else
    test_isolation(_state, filename, init_primary_session,
                   init_secondary_session, sessions_should_be_isolated);
#endif
}

TEST_F(StorageIsolationTest, LegacyConditionallyIsolated) {
    const char* filename = "legacy_isolation_test";
#if TRUSTY_SHIPPING_API_LEVEL < 202604
    /*
     * On pre-202604 devices, legacy (TIPC) clients aren't isolated
     * from each other, so the file will be accessible through the
     * secondary fs.
     */
    bool sessions_should_be_isolated = false;
#else  /* TRUSTY_SHIPPING_API_LEVEL >= 202604 */
    /*
     * On 202604+ devices, legacy sessions _are_ isolated from each
     * other, so the file won't be found through the secondary fs.
     */
    bool sessions_should_be_isolated = true;
#endif /* TRUSTY_SHIPPING_API_LEVEL >= 202604 */

    test_isolation(_state, filename, init_legacy_primary_session,
                   init_legacy_secondary_session, sessions_should_be_isolated);
}

TEST_F(StorageIsolationTest, PrimariesNotIsolated) {
    const char* filename = "primaries_not_isolated_test";
    /*
     * Legacy and regular sessions can access each other's files as long as
     * their client-requested reqs match.
     */
    bool sessions_should_be_isolated = false;

    test_isolation(_state, filename, init_legacy_primary_session,
                   init_primary_session, sessions_should_be_isolated);
}

TEST_F(StorageIsolationTest, SecondariesConditionallyIsolated) {
    const char* filename = "secondaries_isolation_test";
#if TRUSTY_SHIPPING_API_LEVEL < 202604
#if TRUSTY_API_LEVEL < 202604
    /*
     * On pre-202604 devices running a pre-202604 API level, there's no
     * isolation, so the file will be accessible through a regular session on
     * the secondary filesystem.
     */
    bool sessions_should_be_isolated = false;
#else  /* TRUSTY_API_LEVEL >= 202604 */
    /*
     * On pre-202604 devices that have been updated to the 202604 API level,
     * only primary filesystems still use the legacy format. Legacy and regular
     * sessions on the secondary filesystem won't be able to access each other's
     * files.
     *
     * Ideally, they would be, but since legacy sessions on the primary and
     * secondary filesystems can't be isolated (so we don't break backwards
     * compatibility), regular sessions on the secondary filesystem can't be
     * allowed to access the same files as legacy sessions on the secondary
     * filesystem. If they could, they'd also be able to see files on the
     * primary filesystem.
     */
    bool sessions_should_be_isolated = true;
#endif /* TRUSTY_API_LEVEL >= 202604 */
#else  /* TRUSTY_SHIPPING_API_LEVEL >= 202604 */
    /*
     * On 202604+ devices, we don't need to worry about backwards
     * compatibility, so the file can be accessed through a regular and legacy
     * session since they have matching client-requested reqs.
     */
    bool sessions_should_be_isolated = false;
#endif /* TRUSTY_SHIPPING_API_LEVEL >= 202604 */

    test_isolation(_state, filename, init_legacy_secondary_session,
                   init_secondary_session, sessions_should_be_isolated);
}

TEST_F(StorageIsolationTest, PrimaryAccessesLegacySecondary) {
    const char* filename = "primary_and_legacy_secondary_isolation_test";
#if TRUSTY_SHIPPING_API_LEVEL < 202604
    /*
     * On pre-202604 devices, there's either:
     *   - no isolation at all (pre-202604 API level), or
     *   - regular (AIDL) sessions created with reqs matching the canonical
     *     requirements for backing filesystem will be able to access files from
     *     legacy (TIPC) sessions from any of that backing filesystem's
     *     client-facing filesystems. (I.e., an AIDL session using the canonical
     *     requirements for  tr_state_rpmb will be able to access files from
     *     legacy sessions on TP and TDEA.) This is a compatibility mode to
     *     allow client migrations. Note: Access to primary filesystems already
     *     is validated by PrimariesNotIsolated.
     *
     * In either case, the file will be accessible.
     */
    bool sessions_should_be_isolated = false;
#else  /* TRUSTY_SHIPPING_API_LEVEL >= 202604 */
    /*
     * On 202604+ devices, only sessions with matching requirements can access
     * each other's files, so the file won't be accessible.
     */
    bool sessions_should_be_isolated = true;
#endif /* TRUSTY_SHIPPING_API_LEVEL >= 202604 */

    test_isolation(_state, filename, init_legacy_secondary_session,
                   init_primary_session, sessions_should_be_isolated);
}

#if STORAGE_SUPPORT_STAGE_DURING_UDC
TEST_P(StorageUdcTest, StagedWrittenOnUpdate) {
    const char* stage_file = "UdcStagedWrittenOnUpdate";
    struct storage_file_handle file;

    /* Stage creating a file for when the checkpoint completes. */
    open_test_file(&_state->tr, &file, stage_file, FILE_OPEN_CREATE_EXCLUSIVE);
    ASSERT_EQ(false, HasFatalFailure());
    file_close(&file);
    transaction_complete_maybe_stage(&_state->tr);
    EXPECT_EQ(false, _state->tr.failed);

    /* Able to read staged file. */
    transaction_activate(&_state->tr);
    open_test_file(&_state->tr, &file, stage_file, FILE_OPEN_NO_CREATE);
    ASSERT_EQ(false, HasFatalFailure());
    file_close(&file);
    transaction_complete_maybe_stage(&_state->tr);
    EXPECT_EQ(false, _state->tr.failed);

    /* Commit staged changes. */
    udc_test_complete_update(_state);
    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);

    /* Staged file is committed; still visible in-memory. */
    transaction_activate(&_state->tr);
    open_test_file(&_state->tr, &file, stage_file, FILE_OPEN_NO_CREATE);
    ASSERT_EQ(false, HasFatalFailure());
    file_close(&file);
    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);

    /* Reinit fs to clear changes that only exist in-memory. */
    transaction_free(&_state->tr);
    remount_filesystems();
    ASSERT_EQ(false, HasFatalFailure());

    /* Committing staged file was persisted. */
    transaction_init(&_state->tr, *((struct fs**)GetParam()), true);
    open_test_file(&_state->tr, &file, stage_file, FILE_OPEN_NO_CREATE);
    ASSERT_EQ(false, HasFatalFailure());
    file_close(&file);
    enum file_op_result res = file_delete(&_state->tr, stage_file, false);
    EXPECT_EQ(FILE_OP_SUCCESS, res);
    transaction_complete(&_state->tr);
    EXPECT_EQ(false, _state->tr.failed);

test_abort:;
}

TEST_P(StorageUdcTest, StagedDiscardedOnRollback) {
    const char* stage_file = "UdcStagedDiscardedOnRollback";
    struct storage_file_handle file;

    /* Stage creating a file for when the checkpoint completes. */
    open_test_file(&_state->tr, &file, stage_file, FILE_OPEN_CREATE_EXCLUSIVE);
    ASSERT_EQ(false, HasFatalFailure());
    file_close(&file);
    transaction_complete_maybe_stage(&_state->tr);
    EXPECT_EQ(false, _state->tr.failed);

    /* Able to read staged file. */
    transaction_activate(&_state->tr);
    open_test_file(&_state->tr, &file, stage_file, FILE_OPEN_NO_CREATE);
    ASSERT_EQ(false, HasFatalFailure());
    file_close(&file);
    transaction_complete_maybe_stage(&_state->tr);
    EXPECT_EQ(false, _state->tr.failed);

    udc_test_fail_update(_state);
    ASSERT_EQ(false, HasFatalFailure());

    /* Staged changes discarded, so file no longer exists. */
    open_test_file_etc(&_state->tr, &file, stage_file, FILE_OPEN_NO_CREATE,
                       FILE_OP_ERR_NOT_FOUND, false);
    ASSERT_EQ(false, HasFatalFailure());
    transaction_complete(&_state->tr);
    ASSERT_EQ(false, _state->tr.failed);

test_abort:;
}
#endif /* STORAGE_SUPPORT_STAGE_DURING_UDC */

#if HAS_FS_TDP
#define TEST_FILESYSTEMS                             \
    testing_Values(&test_block_device.tr_state_rpmb, \
                   &test_block_device.tr_state_ns,   \
                   &test_block_device.tr_state_ns_tdp)
#else
#define TEST_FILESYSTEMS                             \
    testing_Values(&test_block_device.tr_state_rpmb, \
                   &test_block_device.tr_state_ns)
#endif /* HAS_FS_TDP */

void fs_to_string(const void* param, char* buf, size_t buf_size) {
    struct fs* fs = *(struct fs**)param;
    strncpy(buf, fs->name, buf_size);
}

INSTANTIATE_TEST_SUITE_P(Filesystem,
                         StorageTest,
                         TEST_FILESYSTEMS,
                         fs_to_string);
INSTANTIATE_TEST_SUITE_P(Filesystem,
                         StorageUdcTest,
                         TEST_FILESYSTEMS,
                         fs_to_string);
INSTANTIATE_TEST_SUITE_P(Filesystem,
                         StorageUdcDataPartitionTest,
                         TEST_FILESYSTEMS,
                         fs_to_string);

int main(int argc, const char* argv[]) {
    int rc = 1;
    handle_t null_handle = 0;
    char* exec_filename = NULL;

    crypt_init();
    block_cache_init();

    exec_filename = strdup(argv[0]);
    if (!exec_filename) {
        goto err;
    }
    const char* dir = dirname(exec_filename);
    if (!init_rpmb_state(dir)) {
        goto err;
    }
    hset = tipc_hset_create();
    if (IS_ERR(hset)) {
        fprintf(stderr, "%s: tipc_hset_create failed (%d)\n", __func__, rc);
    }
    hwkey_session = hwkey_open();
    if (hwkey_session < 0) {
        fprintf(stderr, "%s: hwkey_open failed (%d)\n", __func__, rc);
    }
    rc = block_device_tipc_init(&test_block_device, null_handle,
                                &storage_test_key, NULL, hwkey_session);
    if (rc < 0) {
        fprintf(stderr, "%s: block_device_tipc_init failed (%d)\n", __func__,
                rc);
        goto err;
    }
    rc = storage_tipc_service_init(&test_tipc_service, &test_block_device,
                                   hset);
    if (rc < 0) {
        fprintf(stderr, "%s: block_device_tipc_init failed (%d)\n", __func__,
                rc);
        goto init_err;
    }

    rc = RUN_ALL_TESTS() ? 0 : 1;

    storage_tipc_service_destroy(&test_tipc_service, &test_block_device);

init_err:
    block_device_tipc_destroy(&test_block_device);
err:
    crypt_shutdown();
    block_cache_destroy();
    destroy_rpmb_state();
    if (exec_filename)
        free(exec_filename);

    (void)file_test;

    return rc;
}
