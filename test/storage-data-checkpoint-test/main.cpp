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

#define TLOG_TAG "ss-data-checkpoint-test"

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include <android/hardware/security/see/storage/Availability.h>
#include <android/hardware/security/see/storage/CreationMode.h>
#include <android/hardware/security/see/storage/FileMode.h>
#include <android/hardware/security/see/storage/Filesystem.h>
#include <android/hardware/security/see/storage/IFile.h>
#include <android/hardware/security/see/storage/ISecureStorage.h>
#include <android/hardware/security/see/storage/IStorageSession.h>
#include <android/hardware/security/see/storage/Integrity.h>
#include <android/hardware/security/see/storage/OpenOptions.h>
#include <binder/IBinder.h>
#include <binder/RpcServerTrusty.h>
#include <binder/RpcTransportTipcTrusty.h>
#include <interface/storage/storage_aidl/ports.h>
#include <lib/storage/storage.h>
#include <lib/tipc/tipc.h>
#include <lib/unittest/unittest.h>
#include <trusty/time.h>
#include <trusty_unittest.h>

/*
 * Needs to be included after AIDL files; definition of ERR_NOT_FOUND macro
 * breaks the AIDL definition of ISecureStorage::ERR_NOT_FOUND.
 */
#include <uapi/err.h>
static const int err_not_found = ERR_NOT_FOUND;
#undef ERR_NOT_FOUND
static const int ERR_NOT_FOUND = err_not_found;

using ::android::IBinder;
using ::android::RpcSession;
using ::android::RpcTransportCtxFactoryTipcTrusty;
using ::android::sp;
using ::android::status_t;
using ::android::binder::Status;
using ::android::binder::unique_fd;
using ::android::hardware::security::see::storage::Availability;
using ::android::hardware::security::see::storage::CreationMode;
using ::android::hardware::security::see::storage::FileMode;
using ::android::hardware::security::see::storage::Filesystem;
using ::android::hardware::security::see::storage::IFile;
using ::android::hardware::security::see::storage::Integrity;
using ::android::hardware::security::see::storage::ISecureStorage;
using ::android::hardware::security::see::storage::IStorageSession;
using ::android::hardware::security::see::storage::OpenOptions;

enum class FsType {
    TP,
    TDEA,
    TD,
    TDP,
    NSP,
};

static FsType storage_test_client_fs;
static const uint8_t data[] = {0, 1, 2, 3, 4, 5, 6, 7};
static constexpr size_t kChunkSize = 256;

// TODO: Get these from central location
static constexpr size_t kBlockCacheSize = 64;
static constexpr size_t kMaxBlockSize = 2048;
// Should be too large to fit in block cache.
static constexpr size_t kLargeFileSize = kBlockCacheSize * kMaxBlockSize;

static_assert(sizeof(data) <= kChunkSize, "Data must fit inside a chunk.");
static_assert(kChunkSize % sizeof(data) == 0,
              "Data must fit into a chunk an integer number of times");
static_assert(kLargeFileSize % kChunkSize == 0,
              "Large file must evenly divide into chunks.");

static const char tipc_normal_file[] = "test_data_checkpoint_normal_tipc";
static const char tipc_staged_file[] = "test_data_checkpoint_staged_tipc";
static const char tipc_abandon_file[] = "test_data_checkpoint_abandon_tipc";
static const char aidl_normal_file[] = "test_data_checkpoint_normal_aidl";
static const char aidl_staged_file[] = "test_data_checkpoint_staged_aidl";
static const char aidl_abandon_file[] = "test_data_checkpoint_abandon_aidl";
static const char nonexistent_file[] = "test_data_checkpoint_null";

struct TipcTest {
    FsType client_fs;
    storage_session_t ss;

    void SetUp(FsType fs) {
        client_fs = fs;

        int rc = storage_open_session(&ss, fs_port(client_fs));
        ASSERT_EQ(NO_ERROR, rc);

    test_abort:;
    }

    void TearDown() { storage_close_session(ss); }

private:
    static const char* fs_port(FsType fs_type) {
        switch (fs_type) {
        case FsType::TP:
            return STORAGE_CLIENT_TP_PORT;
        case FsType::TDEA:
            return STORAGE_CLIENT_TDEA_PORT;
        case FsType::TD:
            return STORAGE_CLIENT_TD_PORT;
        case FsType::TDP:
            return STORAGE_CLIENT_TDP_PORT;
        case FsType::NSP:
            return STORAGE_CLIENT_NSP_PORT;
        }
    }
};

struct AidlTest {
    FsType client_fs;
    sp<ISecureStorage> aidl_service;
    sp<IStorageSession> ss = nullptr;

    void SetUp(FsType fs) {
#if STORAGE_AIDL_ENABLED
        bool enable_test;
        Status ret;
        Filesystem client_reqs;

        aidl_service = GetService();
        ASSERT_NE(nullptr, aidl_service.get(),
                  "Did not connect to ISecureStorage");

        client_fs = fs;

        enable_test = fs_reqs(client_fs, &client_reqs);
        if (!enable_test) {
            GTEST_SKIP();
        }

        ret = aidl_service->startSession(client_reqs, &ss);
        ASSERT_EQ(true, ret.isOk());
#else
        GTEST_SKIP();
#endif  // STORAGE_AIDL_ENABLED

    test_abort:;
    }

    void TearDown() {
        ss = nullptr;
        aidl_service = nullptr;
    }

private:
    static bool fs_reqs(FsType fs, Filesystem* out) {
        switch (fs) {
        case FsType::TP:
            *out = Filesystem();
            out->integrity = Integrity::TAMPER_PROOF_AT_REST;
            out->availability = Availability::AFTER_USERDATA;
            out->persistent = true;
            return true;
        case FsType::TDEA:
            *out = Filesystem();
            out->integrity = Integrity::TAMPER_DETECT;
            out->availability = Availability::BEFORE_USERDATA;
            out->persistent = true;
            return true;
        case FsType::TD:
            *out = Filesystem();
            out->integrity = Integrity::TAMPER_DETECT;
            out->availability = Availability::AFTER_USERDATA;
            out->persistent = false;
            return true;
        case FsType::TDP:
            *out = Filesystem();
            out->integrity = Integrity::TAMPER_DETECT;
            out->availability = Availability::AFTER_USERDATA;
            out->persistent = true;
            return true;
        case FsType::NSP:
            /* AIDL service never accesses NSP currently */
            return false;
        }
    }

    static sp<ISecureStorage> GetService() {
        int rc;
        sp<android::RpcSession> sess;
        unique_fd chan_fd;
        status_t status;
        sp<IBinder> root;

        rc = connect(STORAGE_ISECURE_STORAGE_PORT, IPC_CONNECT_WAIT_FOR_PORT);
        ASSERT_LE(0, rc,
                  "Couldn't connect to IStorageService port (%s) err: %d\n",
                  STORAGE_ISECURE_STORAGE_PORT, rc);

        sess = RpcSession::make(RpcTransportCtxFactoryTipcTrusty::make());
        ASSERT_NE(nullptr, sess.get(), "Failed to make RPC session.\n");

        chan_fd.reset(rc);
        status = sess->setupPreconnectedClient(std::move(chan_fd),
                                               []() { return unique_fd(); });
        ASSERT_EQ(android::OK, status,
                  "Error (%d) during setupPreconnectedClient\n", status);

        root = sess->getRootObject();
        ASSERT_NE(nullptr, root.get(), "Couldn't get root object.\n");

        return ISecureStorage::asInterface(root);

    test_abort:;
        return nullptr;
    }
};

using TipcTest_t = TipcTest;
TEST_F_SETUP(TipcTest) {
    _state->SetUp(storage_test_client_fs);
}
TEST_F_TEARDOWN(TipcTest) {
    _state->TearDown();
}

using AidlTest_t = AidlTest;
TEST_F_SETUP(AidlTest) {
    _state->SetUp(storage_test_client_fs);
}
TEST_F_TEARDOWN(AidlTest) {
    _state->TearDown();
}

#define TEST_F_TIPC(suite_name, test_name)          \
    TEST_F_CUSTOM_ARGS(suite_name##Tipc, test_name, \
                       (state.client_fs, state.ss), \
                       (FsType client_fs, storage_session_t ss))

#define TEST_F_AIDL(suite_name, test_name)          \
    TEST_F_CUSTOM_ARGS(suite_name##Aidl, test_name, \
                       (state.client_fs, state.ss), \
                       (FsType client_fs, sp<IStorageSession> ss))

#define TEST_FIXTURE_ALIAS_TIPC(suite_name) \
    TEST_FIXTURE_ALIAS(suite_name##Tipc, TipcTest)

#define TEST_FIXTURE_ALIAS_AIDL(suite_name) \
    TEST_FIXTURE_ALIAS(suite_name##Aidl, AidlTest)

#define TEST_FIXTURE_ALIAS_BOTH(suite_name) \
    TEST_FIXTURE_ALIAS_TIPC(suite_name)     \
    TEST_FIXTURE_ALIAS_AIDL(suite_name)

TEST_FIXTURE_ALIAS_BOTH(DataCheckpointWrite)
TEST_FIXTURE_ALIAS_BOTH(DataCheckpointAbandon)
TEST_FIXTURE_ALIAS_BOTH(DataCheckpointReadStaged)
TEST_FIXTURE_ALIAS_BOTH(DataCheckpointReadNothing)
TEST_FIXTURE_ALIAS_BOTH(DataCheckpointClean)

TEST_FIXTURE_ALIAS_TIPC(DataCheckpointCommit)

TEST_F_TIPC(DataCheckpointWrite, Normal) {
    int rc;
    file_handle_t handle;

    /* Create file; it shouldn't already exist. Works b/c not committing. */
    rc = storage_open_file(
            ss, &handle, tipc_normal_file,
            STORAGE_FILE_OPEN_CREATE | STORAGE_FILE_OPEN_CREATE_EXCLUSIVE, 0);
    ASSERT_EQ(NO_ERROR, rc);

    /* Write to file. Still no commit. */
    rc = storage_write(handle, 0, &data, sizeof(data), 0);
    EXPECT_EQ(sizeof(data), rc);

    storage_close_file(handle);

    /* Commit fails because checkpoint is active. */
    rc = storage_end_transaction(ss, true);
    EXPECT_EQ(ERR_BUSY, rc);

test_abort:;
}

TEST_F_TIPC(DataCheckpointWrite, Staged) {
    int rc;
    file_handle_t handle;

    /* Create file; it shouldn't already exist. */
    rc = storage_open_file(
            ss, &handle, tipc_staged_file,
            STORAGE_FILE_OPEN_CREATE | STORAGE_FILE_OPEN_CREATE_EXCLUSIVE, 0);
    ASSERT_EQ(NO_ERROR, rc);

    /* Write to file. */
    rc = storage_write(handle, 0, &data, sizeof(data), 0);
    EXPECT_EQ(sizeof(data), rc);

    storage_close_file(handle);

    /* Stage the create and the write. */
    rc = storage_stage_transaction(ss);
    EXPECT_EQ(NO_ERROR, rc);

test_abort:;
}

TEST_F_TIPC(DataCheckpointAbandon, Small) {
    int rc;
    file_handle_t handle;

    /* Create file; it shouldn't already exist. Works b/c not committing. */
    rc = storage_open_file(
            ss, &handle, tipc_abandon_file,
            STORAGE_FILE_OPEN_CREATE | STORAGE_FILE_OPEN_CREATE_EXCLUSIVE, 0);
    ASSERT_EQ(NO_ERROR, rc);

    /* Write to file, small enough that it still fits in the block cache. */
    rc = storage_write(handle, 0, &data, sizeof(data), 0);
    EXPECT_EQ(sizeof(data), rc);

    storage_close_file(handle);

    /* Abandon the changes. */
    rc = storage_end_transaction(ss, false);
    EXPECT_EQ(NO_ERROR, rc);

test_abort:;
}

TEST_F_TIPC(DataCheckpointAbandon, Large) {
    int rc;
    file_handle_t handle;
    std::vector<uint8_t> data_chunk;
    data_chunk.reserve(kChunkSize);

    /* Create file; it shouldn't already exist. Works b/c not committing. */
    rc = storage_open_file(
            ss, &handle, tipc_abandon_file,
            STORAGE_FILE_OPEN_CREATE | STORAGE_FILE_OPEN_CREATE_EXCLUSIVE, 0);
    ASSERT_EQ(NO_ERROR, rc);

    /* Write to file, large enough that block cache needs to flush to disk. */
    for (size_t chunk_start = 0; chunk_start < kLargeFileSize;
         chunk_start += kChunkSize) {
        for (size_t i = 0; i < kChunkSize; i += sizeof(data)) {
            for (size_t j = 0; j < sizeof(data); ++j) {
                data_chunk.push_back(data[j]);
            }
        }

        rc = storage_write(handle, chunk_start, &data_chunk, data_chunk.size(),
                           0);
        EXPECT_EQ(data_chunk.size(), rc);
        data_chunk.clear();
    }

    storage_close_file(handle);

    /* Abandon the changes. */
    rc = storage_end_transaction(ss, false);
    EXPECT_EQ(NO_ERROR, rc);

test_abort:;
}

TEST_F_TIPC(DataCheckpointReadStaged, NormalAbsent) {
    int rc;
    file_handle_t handle;

    /* File doesn't exist because write during checkpoint failed. */
    rc = storage_open_file(ss, &handle, tipc_normal_file, 0, 0);
    if (rc == NO_ERROR) {
        storage_close_file(handle);
    }
    EXPECT_EQ(ERR_NOT_FOUND, rc);

    /* Discard transaction. */
    rc = storage_end_transaction(ss, false);
    EXPECT_EQ(NO_ERROR, rc);
}

TEST_F_TIPC(DataCheckpointReadStaged, StagedPresent) {
    int rc;
    file_handle_t handle;
    uint8_t buf[sizeof(data)];
    size_t n;

    /* Staged changes still exist. */
    rc = storage_open_file(ss, &handle, tipc_staged_file, 0, 0);
    ASSERT_EQ(NO_ERROR, rc);

    /* Contents are same as we staged. */
    rc = storage_read(handle, 0, &buf, sizeof(buf));
    EXPECT_EQ(sizeof(buf), rc);
    if (rc > 0) {
        n = std::min(sizeof(buf), static_cast<size_t>(rc));
        for (size_t i = 0; i < n; ++i) {
            EXPECT_EQ(data[i], buf[i]);
        }
    }
    storage_close_file(handle);

    /* Discard transaction. */
    rc = storage_end_transaction(ss, false);
    EXPECT_EQ(NO_ERROR, rc);

test_abort:;
}

TEST_F_TIPC(DataCheckpointCommit, EmptyTransaction) {
    int rc;
    file_handle_t handle;

    /* Do any operation to activate transaction. The result doesn't matter. */
    rc = storage_open_file(ss, &handle, nonexistent_file,
                           STORAGE_FILE_OPEN_CREATE, 0);
    EXPECT_EQ(NO_ERROR, rc);
    if (rc == NO_ERROR) {
        storage_close_file(handle);
    }
    rc = storage_delete_file(ss, nonexistent_file, 0);
    EXPECT_EQ(NO_ERROR, rc);

    /* Transaction complete will commit staged changes. */
    rc = storage_end_transaction(ss, true);
    EXPECT_EQ(NO_ERROR, rc);

test_abort:;
}

TEST_F_TIPC(DataCheckpointReadNothing, NormalAbsent) {
    int rc;
    file_handle_t handle;

    /* File doesn't exist because write during checkpoint failed. */
    rc = storage_open_file(ss, &handle, tipc_normal_file, 0, 0);
    if (rc == NO_ERROR) {
        storage_close_file(handle);
    }
    EXPECT_EQ(ERR_NOT_FOUND, rc);

    /* Discard transaction. */
    rc = storage_end_transaction(ss, false);
    EXPECT_EQ(NO_ERROR, rc);
}

TEST_F_TIPC(DataCheckpointReadNothing, StagedAbsent) {
    int rc;
    file_handle_t handle;

    /* File doesn't exist because staged changes were discarded. */
    rc = storage_open_file(ss, &handle, tipc_staged_file, 0, 0);
    if (rc == NO_ERROR) {
        storage_close_file(handle);
    }
    EXPECT_EQ(ERR_NOT_FOUND, rc);

    /* Discard transaction. */
    rc = storage_end_transaction(ss, false);
    EXPECT_EQ(NO_ERROR, rc);
}

TEST_F_TIPC(DataCheckpointClean, NormalDelete) {
    int rc;

    /* File only would have been written if another test failed; delete it. */
    rc = storage_delete_file(ss, tipc_normal_file, STORAGE_OP_COMPLETE);
    rc = (rc == ERR_NOT_FOUND) ? NO_ERROR : rc;
    EXPECT_EQ(NO_ERROR, rc);
}

TEST_F_TIPC(DataCheckpointClean, StagedDelete) {
    int rc;

    /* If checkpoint committed, file should exist. Delete it either way. */
    rc = storage_delete_file(ss, tipc_staged_file, STORAGE_OP_COMPLETE);
    rc = (rc == ERR_NOT_FOUND) ? NO_ERROR : rc;
    EXPECT_EQ(NO_ERROR, rc);
}

TEST_F_TIPC(DataCheckpointClean, NonexistentDelete) {
    int rc;

    /* File only would have been written if another test failed; delete it. */
    rc = storage_delete_file(ss, nonexistent_file, STORAGE_OP_COMPLETE);
    rc = (rc == ERR_NOT_FOUND) ? NO_ERROR : rc;
    EXPECT_EQ(NO_ERROR, rc);
}

static OpenOptions create_exclusive() {
    OpenOptions result;
    result.createMode = CreationMode::CREATE_EXCLUSIVE;
    result.accessMode = FileMode::READ_WRITE;
    result.truncateOnOpen = true;
    return result;
}
static OpenOptions no_create() {
    OpenOptions result;
    result.createMode = CreationMode::NO_CREATE;
    result.accessMode = FileMode::READ_WRITE;
    result.truncateOnOpen = false;
    return result;
}

TEST_F_AIDL(DataCheckpointWrite, Normal) {
    auto vec_data = std::vector<uint8_t>(data, data + sizeof(data));
    sp<IFile> file;
    int64_t written;
    Status ret;

    /* Create and write. Works b/c not committing. */
    ret = ss->openFile(aidl_normal_file, create_exclusive(), &file);
    ASSERT_EQ(true, ret.isOk());
    ret = file->write(0, vec_data, &written);
    ASSERT_EQ(true, ret.isOk());
    ASSERT_EQ(vec_data.size(), written);

    /* Commit fails because checkpoint is active. */
    ret = ss->commitChanges();
    ASSERT_EQ(Status::EX_SERVICE_SPECIFIC, ret.exceptionCode());
    EXPECT_EQ(ISecureStorage::ERR_BAD_TRANSACTION,
              ret.serviceSpecificErrorCode());

test_abort:;
}

TEST_F_AIDL(DataCheckpointWrite, Staged) {
    auto vec_data = std::vector<uint8_t>(data, data + sizeof(data));
    sp<IFile> file;
    int64_t written;
    Status ret;

    /* Create and write. */
    ret = ss->openFile(aidl_staged_file, create_exclusive(), &file);
    ASSERT_EQ(true, ret.isOk());
    ret = file->write(0, vec_data, &written);
    ASSERT_EQ(true, ret.isOk());
    ASSERT_EQ(vec_data.size(), written);

    /* Stage changes because checkpoint is active. */
    ret = ss->stageChangesForCommitOnAbUpdateComplete();
    EXPECT_EQ(true, ret.isOk());

test_abort:;
}

TEST_F_AIDL(DataCheckpointAbandon, Small) {
    auto vec_data = std::vector<uint8_t>(data, data + sizeof(data));
    sp<IFile> file;
    int64_t written;
    Status ret;

    /* Create file; it shouldn't already exist. Works b/c not committing. */
    ret = ss->openFile(aidl_abandon_file, create_exclusive(), &file);
    ASSERT_EQ(true, ret.isOk());

    /* Write to file, small enough that it still fits in the block cache. */
    ret = file->write(0, vec_data, &written);
    ASSERT_EQ(true, ret.isOk());
    ASSERT_EQ(vec_data.size(), written);

    /* Abandon the changes. */
    file = nullptr;
    ret = ss->abandonChanges();
    EXPECT_EQ(true, ret.isOk());

test_abort:;
}

TEST_F_AIDL(DataCheckpointAbandon, Large) {
    sp<IFile> file;
    int64_t written;
    Status ret;
    std::vector<uint8_t> data_chunk;
    data_chunk.reserve(kChunkSize);

    /* Create file; it shouldn't already exist. Works b/c not committing. */
    ret = ss->openFile(aidl_abandon_file, create_exclusive(), &file);
    ASSERT_EQ(true, ret.isOk());

    /* Write to file, large enough that block cache needs to flush to disk. */
    for (size_t chunk_start = 0; chunk_start < kLargeFileSize;
         chunk_start += kChunkSize) {
        for (size_t i = 0; i < kChunkSize; i += sizeof(data)) {
            for (size_t j = 0; j < sizeof(data); ++j) {
                data_chunk.push_back(data[j]);
            }
        }

        ret = file->write(chunk_start, data_chunk, &written);
        ASSERT_EQ(true, ret.isOk());
        ASSERT_EQ(data_chunk.size(), written);
        data_chunk.clear();
    }

    /* Abandon the changes. */
    file = nullptr;
    ret = ss->abandonChanges();
    EXPECT_EQ(true, ret.isOk());

test_abort:;
}

TEST_F_AIDL(DataCheckpointReadStaged, NormalAbsent) {
    sp<IFile> file;
    Status ret;

    /* File doesn't exist because commit during checkpoint failed. */
    ret = ss->openFile(aidl_normal_file, no_create(), &file);
    ASSERT_EQ(Status::EX_SERVICE_SPECIFIC, ret.exceptionCode());
    EXPECT_EQ(ISecureStorage::ERR_NOT_FOUND, ret.serviceSpecificErrorCode());

test_abort:;
}

TEST_F_AIDL(DataCheckpointReadStaged, StagedPresent) {
    sp<IFile> file;
    Status ret;
    std::vector<uint8_t> read_data;
    size_t n;

    /* Staged changes still exist. */
    ret = ss->openFile(aidl_staged_file, no_create(), &file);
    ASSERT_EQ(true, ret.isOk());
    ret = file->read(sizeof(data), 0, &read_data);
    ASSERT_EQ(true, ret.isOk());

    /* Contents are the same as were written. */
    EXPECT_EQ(sizeof(data), read_data.size());
    n = std::min(sizeof(data), read_data.size());
    for (size_t i = 0; i < n; ++i) {
        EXPECT_EQ(data[i], read_data[i]);
    }

test_abort:;
}

TEST_F_AIDL(DataCheckpointReadNothing, NormalAbsent) {
    sp<IFile> file;
    Status ret;

    /* File doesn't exist because commit during checkpoint failed. */
    ret = ss->openFile(aidl_normal_file, no_create(), &file);
    ASSERT_EQ(Status::EX_SERVICE_SPECIFIC, ret.exceptionCode());
    EXPECT_EQ(ISecureStorage::ERR_NOT_FOUND, ret.serviceSpecificErrorCode());

test_abort:;
}

TEST_F_AIDL(DataCheckpointReadNothing, StagedAbsent) {
    sp<IFile> file;
    Status ret;

    /* File doesn't exist because staging changes is unimplemented. */
    ret = ss->openFile(aidl_staged_file, no_create(), &file);
    ASSERT_EQ(Status::EX_SERVICE_SPECIFIC, ret.exceptionCode());
    EXPECT_EQ(ISecureStorage::ERR_NOT_FOUND, ret.serviceSpecificErrorCode());

test_abort:;
}

TEST_F_AIDL(DataCheckpointClean, NormalDelete) {
    Status ret;

    /* File shouldn't exist, but delete it if it does. */
    ret = ss->deleteFile(aidl_normal_file);
    if (!ret.isOk()) {
        ASSERT_EQ(Status::EX_SERVICE_SPECIFIC, ret.exceptionCode());
        EXPECT_EQ(ISecureStorage::ERR_NOT_FOUND,
                  ret.serviceSpecificErrorCode());
    }

test_abort:;
}

TEST_F_AIDL(DataCheckpointClean, StagedDelete) {
    Status ret;

    /* If checkpoint committed, file should exist. Delete it either way. */
    ret = ss->deleteFile(aidl_staged_file);
    if (!ret.isOk()) {
        ASSERT_EQ(Status::EX_SERVICE_SPECIFIC, ret.exceptionCode());
        EXPECT_EQ(ISecureStorage::ERR_NOT_FOUND,
                  ret.serviceSpecificErrorCode());
    }

test_abort:;
}

struct storage_unittest {
    struct unittest unittest;
    FsType client;
    const char* suite_names[2];
};

static bool run_test(struct unittest* test) {
    struct storage_unittest* storage_test =
            containerof(test, struct storage_unittest, unittest);
    storage_test_client_fs = storage_test->client;

    bool all_success = true;
    for (const char* suite_name : storage_test->suite_names) {
        /*
         * If this storage_unittest doesn't include both and AIDL and TIPC
         * suite, the missing ones will be nullptr.
         */
        if (suite_name != nullptr) {
            all_success &= RUN_ALL_SUITE_TESTS(suite_name);
        }
    }

    return all_success;
}

#define PORT_BASE "com.android.storage-data-checkpoint-test."

#define DEFINE_STORAGE_UNIT_TEST(fs, fs_name, port_suffix, suite_name_vals...) \
    {                                                                          \
            .unittest =                                                        \
                    {                                                          \
                            .port_name = PORT_BASE fs_name port_suffix,        \
                            .run_test = run_test,                              \
                    },                                                         \
            .client = (fs),                                                    \
            .suite_names = {suite_name_vals},                                  \
    }

#define DEFINE_STORAGE_UNIT_TESTS_TRANSPORT(fs, fs_name, port_suffix, \
                                            suite_name_base)          \
    DEFINE_STORAGE_UNIT_TEST((fs), fs_name, port_suffix,              \
                             suite_name_base "Tipc", suite_name_base "Aidl")

#define DEFINE_STORAGE_UNIT_TESTS_FS(fs, fs_name)                              \
    DEFINE_STORAGE_UNIT_TESTS_TRANSPORT((fs), fs_name, ".write",               \
                                        "DataCheckpointWrite"),                \
            DEFINE_STORAGE_UNIT_TESTS_TRANSPORT((fs), fs_name, ".abandon",     \
                                                "DataCheckpointAbandon"),      \
            DEFINE_STORAGE_UNIT_TESTS_TRANSPORT((fs), fs_name, ".readstaged",  \
                                                "DataCheckpointReadStaged"),   \
            DEFINE_STORAGE_UNIT_TEST((fs), fs_name, ".commit",                 \
                                     "DataCheckpointCommitTipc"),              \
            DEFINE_STORAGE_UNIT_TESTS_TRANSPORT((fs), fs_name, ".readnothing", \
                                                "DataCheckpointReadNothing"),  \
            DEFINE_STORAGE_UNIT_TESTS_TRANSPORT((fs), fs_name, ".clean",       \
                                                "DataCheckpointClean")

int main(void) {
    static struct storage_unittest storage_unittests[] = {
            DEFINE_STORAGE_UNIT_TESTS_FS(FsType::NSP, "nsp"),
            DEFINE_STORAGE_UNIT_TESTS_FS(FsType::TD, "td"),
            DEFINE_STORAGE_UNIT_TESTS_FS(FsType::TDP, "tdp"),
            DEFINE_STORAGE_UNIT_TESTS_FS(FsType::TDEA, "tdea"),
            DEFINE_STORAGE_UNIT_TESTS_FS(FsType::TP, "tp"),
    };
    static struct unittest* unittests[countof(storage_unittests)];

    for (size_t i = 0; i < countof(storage_unittests); i++) {
        unittests[i] = &storage_unittests[i].unittest;
    }

    return unittest_main(unittests, countof(unittests));
}
