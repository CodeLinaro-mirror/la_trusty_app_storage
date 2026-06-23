/*
 * Copyright (C) 2024 The Android Open Source Project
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

#include "aidl_service.h"

#include <cassert>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

#include <trusty_ipc.h>
#include <storage_consts.h>

#include <interface/storage/storage_aidl/ports.h>

#include <binder/ParcelFileDescriptor.h>
#include <binder/RpcServerTrusty.h>
#include <binder/Status.h>
#include <binder/unique_fd.h>
#include <lib/tipc/peer_id.h>
#include <uapi/trusty_peer_id.h>
#include <utils/Errors.h>

#include <android/hardware/security/see/storage/Availability.h>
#include <android/hardware/security/see/storage/BnDir.h>
#include <android/hardware/security/see/storage/BnFile.h>
#include <android/hardware/security/see/storage/BnSecureStorage.h>
#include <android/hardware/security/see/storage/BnStorageSession.h>
#include <android/hardware/security/see/storage/CreationMode.h>
#include <android/hardware/security/see/storage/FileMode.h>
#include <android/hardware/security/see/storage/Filesystem.h>
#include <android/hardware/security/see/storage/IDir.h>
#include <android/hardware/security/see/storage/IFile.h>
#include <android/hardware/security/see/storage/ISecureStorage.h>
#include <android/hardware/security/see/storage/IStorageSession.h>
#include <android/hardware/security/see/storage/Integrity.h>
#include <android/hardware/security/see/storage/OpenOptions.h>
#include <android/trusty/handover/BnTrustedServicesHandover.h>

#include <trusted_hal_stability_ext.h>

#include "block_device_tipc.h"
#include "client.h"
#include "client_session.h"
#include "file.h"
#include "storage_limits.h"
#include "fs_reqs.h"

using ::android::RpcServerTrusty;
using ::android::RpcSession;
using ::android::sp;
using ::android::status_t;
using ::android::wp;
using ::android::binder::Status;
using ::android::binder::unique_fd;
using ::android::hardware::security::see::storage::Availability;
using ::android::hardware::security::see::storage::BnDir;
using ::android::hardware::security::see::storage::BnFile;
using ::android::hardware::security::see::storage::BnSecureStorage;
using ::android::hardware::security::see::storage::BnStorageSession;
using ::android::hardware::security::see::storage::CreationMode;
using ::android::hardware::security::see::storage::FileMode;
using ::android::hardware::security::see::storage::Filesystem;
using ::android::hardware::security::see::storage::IDir;
using ::android::hardware::security::see::storage::IFile;
using ::android::hardware::security::see::storage::Integrity;
using ::android::hardware::security::see::storage::ISecureStorage;
using ::android::hardware::security::see::storage::IStorageSession;
using ::android::hardware::security::see::storage::OpenOptions;
using ::android::os::ParcelFileDescriptor;
using ::android::trusty::handover::BnTrustedServicesHandover;

#define SS_ERR(args...) fprintf(stderr, "ss-aidl: " args)

namespace storage_service {
namespace {

constexpr uint32_t kAclFlags =
#if TEST_BUILD
        IPC_PORT_ALLOW_TA_CONNECT | IPC_PORT_ALLOW_NS_CONNECT;
#else
        IPC_PORT_ALLOW_TA_CONNECT;
#endif

constexpr size_t kMaxBufferSize = STORAGE_MAX_BUFFER_SIZE;

static Status status_from_storage_err(storage_err err) {
    switch (err) {
    case storage_err::STORAGE_NO_ERROR:
        return Status::ok();
    case storage_err::STORAGE_ERR_GENERIC:
        return Status::fromExceptionCode(Status::EX_ILLEGAL_STATE);
    case storage_err::STORAGE_ERR_NOT_VALID:
        return Status::fromExceptionCode(Status::EX_ILLEGAL_ARGUMENT);
    case storage_err::STORAGE_ERR_UNIMPLEMENTED:
        return Status::fromExceptionCode(Status::EX_UNSUPPORTED_OPERATION);
    case storage_err::STORAGE_ERR_ACCESS:
        return Status::fromExceptionCode(Status::EX_ILLEGAL_STATE);
    case storage_err::STORAGE_ERR_NOT_FOUND:
        return Status::fromServiceSpecificError(ISecureStorage::ERR_NOT_FOUND);
    case storage_err::STORAGE_ERR_EXIST:
        return Status::fromServiceSpecificError(
                ISecureStorage::ERR_ALREADY_EXISTS);
    case storage_err::STORAGE_ERR_TRANSACT:
        return Status::fromServiceSpecificError(
                ISecureStorage::ERR_BAD_TRANSACTION);
    case storage_err::STORAGE_ERR_NOT_ALLOWED:
        return Status::fromExceptionCode(Status::EX_ILLEGAL_STATE);
    case storage_err::STORAGE_ERR_CORRUPTED:
        return Status::fromExceptionCode(Status::EX_ILLEGAL_STATE);
    case storage_err::STORAGE_ERR_FS_REPAIRED:
        // TODO: Distinguish rolled back vs reset; catch other tampering
        return Status::fromServiceSpecificError(
                ISecureStorage::ERR_FS_TAMPERED);
    default:
        return Status::fromExceptionCode(Status::EX_UNSUPPORTED_OPERATION,
                                         "Unknown error code.");
    }
}

static file_create_mode create_mode(CreationMode mode) {
    switch (mode) {
    case CreationMode::CREATE_EXCLUSIVE:
        return file_create_mode::FILE_OPEN_CREATE_EXCLUSIVE;
    case CreationMode::CREATE:
        return file_create_mode::FILE_OPEN_CREATE;
    case CreationMode::NO_CREATE:
        return file_create_mode::FILE_OPEN_NO_CREATE;
    }
}

static Status get_reqs(const Filesystem& filesystem, storage_fs_reqs* out) {
    storage_integrity integrity;
    switch (filesystem.integrity) {
    case Integrity::TAMPER_PROOF_AT_REST:
        integrity = STORAGE_INTEGRITY_TAMPER_PROOF;
        break;
    case Integrity::TAMPER_DETECT:
        integrity = STORAGE_INTEGRITY_TAMPER_DETECT;
        break;
    default:
        return Status::fromExceptionCode(
                Status::EX_UNSUPPORTED_OPERATION,
                "Unsupported Filesystem properties: Unknown Integrity "
                "value");
    }

    bool available_early;
    switch (filesystem.availability) {
    case Availability::BEFORE_USERDATA:
        available_early = true;
        break;
    case Availability::AFTER_USERDATA:
        available_early = false;
        break;
    default:
        return Status::fromExceptionCode(
                Status::EX_UNSUPPORTED_OPERATION,
                "Unsupported Filesystem properties: Unknown Availability "
                "value");
    }

    *out = storage_fs_reqs{
            .integrity = integrity,
            .available_early = available_early,
            .persistent = filesystem.persistent,
    };
    return Status::ok();
}

/**
 * get_fs() - Get the legacy port type that minimally satisfies the given
 * requirements.
 *
 * This means we're mapping reqs -> legacy port type -> backing struct fs. We
 * technically could go straight from reqs -> backing struct fs, but it's
 * simpler to share code between the legacy and aidl pathways this way.
 *
 * @reqs: The client requirements to satisfy.
 * @out:  Out param. Set to the resulting port type on success.
 *
 * Returns: OK if there is a supported filesystem that satisfies the
 * requirements; an error status otherwise.
 */
static Status get_fs(storage_fs_reqs reqs, storage_filesystem_type* out) {
    if (reqs.persistent) {
        switch (reqs.integrity) {
        case STORAGE_INTEGRITY_TAMPER_PROOF:
            // TP is always available early.
            *out = STORAGE_TP;
            return Status::ok();
        case STORAGE_INTEGRITY_TAMPER_DETECT:
            // Go on to check Availability.
            break;
        case STORAGE_INTEGRITY_NONE:
            return Status::fromExceptionCode(
                    Status::EX_UNSUPPORTED_OPERATION,
                    "Unsupported Filesystem properties: AIDL does not support "
                    "NONE integrity");
        default:
            return Status::fromExceptionCode(
                    Status::EX_UNSUPPORTED_OPERATION,
                    "Unsupported Filesystem properties: Unknown Integrity "
                    "value");
        }

        if (reqs.available_early) {
            *out = STORAGE_TDEA;
            return Status::ok();
        } else {
            *out = STORAGE_TDP;
            return Status::ok();
        }
    } else {
        switch (reqs.integrity) {
        case STORAGE_INTEGRITY_TAMPER_PROOF:
            return Status::fromExceptionCode(
                    Status::EX_UNSUPPORTED_OPERATION,
                    "Unsupported Filesystem properties: No supported "
                    "filesystems are non-persistent and TAMPER_PROOF_AT_REST.");
        case STORAGE_INTEGRITY_TAMPER_DETECT:
            // Go on to check Availability.
            break;
        case STORAGE_INTEGRITY_NONE:
            return Status::fromExceptionCode(
                    Status::EX_UNSUPPORTED_OPERATION,
                    "Unsupported Filesystem properties: AIDL does not support "
                    "NONE integrity");
        default:
            return Status::fromExceptionCode(
                    Status::EX_UNSUPPORTED_OPERATION,
                    "Unsupported Filesystem properties: Unknown Integrity "
                    "value");
        }

        if (reqs.available_early) {
            return Status::fromExceptionCode(
                    Status::EX_UNSUPPORTED_OPERATION,
                    "Unsupported Filesystem properties: No supported "
                    "filesystems are non-persistent and available before "
                    "userdata.");
        } else {
            *out = STORAGE_TD;
            return Status::ok();
        }
    }
}

class StorageClientSession {
public:
    class Passkey {
    private:
        friend StorageClientSession;
        explicit Passkey() = default;
    };

    // Use Passkey idiom to prevent direct construction but allow std::make_*.
    StorageClientSession(Passkey _key, bool* fs_active)
            : inner_(), active_(fs_active) {}

    // An initialized storage_client_session has pointers into itself; it can't
    // be copied or moved.
    StorageClientSession(const StorageClientSession&) = delete;
    StorageClientSession& operator=(const StorageClientSession&) = delete;
    StorageClientSession(StorageClientSession&&) = delete;
    StorageClientSession& operator=(StorageClientSession&&) = delete;

    static Status Make(struct fs* fs,
                       bool* fs_active,
                       const struct trusty_peer_id* client,
                       size_t client_len,
                       struct storage_fs_reqs reqs,
                       std::shared_ptr<StorageClientSession>* out) {
        auto raw = std::make_unique<StorageClientSession>(Passkey(), fs_active);
        enum storage_err rc = storage_client_session_init(
                &raw->inner_, fs, client, client_len, reqs);
        if (rc != STORAGE_NO_ERROR) {
            // Init failed, so we shouldn't call destroy.
            return status_from_storage_err(rc);
        }

        *out = std::shared_ptr<StorageClientSession>(
                raw.release(), [](StorageClientSession* p) {
                    storage_client_session_destroy(&p->inner_);
                    delete p;
                });
        return Status::ok();
    }

    storage_client_session* get() { return *active_ ? &inner_ : nullptr; }

private:
    storage_client_session inner_;
    bool* active_;
};

class Dir : public BnDir {
public:
    Dir(std::weak_ptr<StorageClientSession> session)
            : session_(std::move(session)),
              last_state_(storage_file_list_flag::STORAGE_FILE_LIST_START),
              last_name_() {}

    Status readNextFilenames(int32_t max_count,
                             std::vector<std::string>* out) final {
        constexpr size_t kMaxFilenames =
                STORAGE_MAX_BUFFER_SIZE / FS_PATH_MAX_SIZE;

        if (max_count < 0) {
            return Status::fromExceptionCode(Status::EX_ILLEGAL_ARGUMENT,
                                             "maxCount must not be negative.");
        }
        size_t max_names = (max_count == 0)
                                   ? kMaxFilenames
                                   : std::min(kMaxFilenames,
                                              static_cast<size_t>(max_count));

        std::shared_ptr<StorageClientSession> session = session_.lock();
        if (session == nullptr) {
            return Status::fromExceptionCode(
                    Status::EX_ILLEGAL_STATE,
                    "IDir cannot be used after its parent session has been destroyed.");
        }
        storage_client_session* client_session = session->get();
        if (client_session == nullptr) {
            return Status::fromStatusT(android::WOULD_BLOCK);
        }

        if (last_state_ == storage_file_list_flag::STORAGE_FILE_LIST_END) {
            return Status::ok();
        }

        ListCallbackData data = {
                .out = out,
                .curr_flags = last_state_,
        };

        storage_err result = storage_file_list(
                client_session, max_names, last_state_, last_name_.data(),
                last_name_.size(), op_flags(),
                [](void* callback_data, size_t max_path_len) { return true; },
                [](void* callback_data, enum storage_file_list_flag flags,
                   const char* path, size_t path_len) {
                    auto& data = *static_cast<ListCallbackData*>(callback_data);

                    data.curr_flags = flags;
                    if (flags ==
                        storage_file_list_flag::STORAGE_FILE_LIST_END) {
                        return;
                    }

                    data.out->emplace_back(path, path_len);

                    // TODO: Do we need to tell the caller whether the file is
                    // committed, added, removed?
                },
                &data);

        last_state_ = data.curr_flags;
        last_name_ = out->empty() ? "" : out->back();

        return status_from_storage_err(result);
    }

private:
    struct ListCallbackData {
        std::vector<std::string>* out;
        enum storage_file_list_flag curr_flags;
    };

    storage_op_flags op_flags() {
        return storage_op_flags{
                .allow_repaired = false,
                .complete_transaction = false,
                .update_checkpoint = false,
                .stage_if_checkpoint = false,
        };
    }

    std::weak_ptr<StorageClientSession> session_;

    enum storage_file_list_flag last_state_;
    std::string last_name_;
};

class File : public BnFile {
public:
    File(std::weak_ptr<StorageClientSession> session,
         uint32_t file_handle,
         FileMode access_mode)
            : session_(std::move(session)),
              file_handle_(file_handle),
              access_mode_(access_mode) {}

    ~File() {
        std::shared_ptr<StorageClientSession> session = session_.lock();
        if (session == nullptr) {
            return;
        }
        storage_client_session* client_session = session->get();
        if (client_session == nullptr) {
            return;
        }

        (void)storage_file_close(client_session, file_handle_, op_flags());
    }

    Status read(int64_t size, int64_t offset, std::vector<uint8_t>* out) final {
        if (access_mode_ != FileMode::READ_ONLY &&
            access_mode_ != FileMode::READ_WRITE) {
            return Status::fromExceptionCode(Status::EX_ILLEGAL_ARGUMENT,
                                             "File not opened for reading.");
        }
        if (size < 0) {
            return Status::fromExceptionCode(Status::EX_ILLEGAL_ARGUMENT,
                                             "Size must not be negative.");
        }
        if (size > std::numeric_limits<uint32_t>::max()) {
            return Status::fromExceptionCode(Status::EX_ILLEGAL_ARGUMENT,
                                             "Size would overflow");
        }
        if (offset < 0) {
            return Status::fromExceptionCode(Status::EX_ILLEGAL_ARGUMENT,
                                             "Offset must not be negative.");
        }
        std::shared_ptr<StorageClientSession> session = session_.lock();
        if (session == nullptr) {
            return Status::fromExceptionCode(
                    Status::EX_ILLEGAL_STATE,
                    "IFile cannot be used after its parent session has been destroyed.");
        }
        storage_client_session* client_session = session->get();
        if (client_session == nullptr) {
            return Status::fromStatusT(android::WOULD_BLOCK);
        }

        out->resize(
                std::min(size, static_cast<int64_t>(STORAGE_MAX_BUFFER_SIZE)));
        size_t out_len = out->size();

        storage_err result =
                storage_file_read(client_session, file_handle_, size, offset,
                                  op_flags(), out->data(), &out_len);

        out->resize(out_len);
        return status_from_storage_err(result);
    }

    Status write(int64_t offset,
                 const std::vector<uint8_t>& buffer,
                 int64_t* out) final {
        if (access_mode_ != FileMode::WRITE_ONLY &&
            access_mode_ != FileMode::READ_WRITE) {
            return Status::fromExceptionCode(Status::EX_ILLEGAL_ARGUMENT,
                                             "File not opened for writing.");
        }
        if (offset < 0) {
            return Status::fromExceptionCode(Status::EX_ILLEGAL_ARGUMENT,
                                             "Offset must not be negative.");
        }
        std::shared_ptr<StorageClientSession> session = session_.lock();
        if (session == nullptr) {
            return Status::fromExceptionCode(
                    Status::EX_ILLEGAL_STATE,
                    "IFile cannot be used after its parent session has been destroyed.");
        }
        storage_client_session* client_session = session->get();
        if (client_session == nullptr) {
            return Status::fromStatusT(android::WOULD_BLOCK);
        }

        storage_err result =
                storage_file_write(session->get(), file_handle_, offset,
                                   buffer.data(), buffer.size(), op_flags());
        if (result != storage_err::STORAGE_NO_ERROR) {
            return status_from_storage_err(result);
        }

        *out = buffer.size();
        return Status::ok();
    }

    Status getSize(int64_t* out) final {
        std::shared_ptr<StorageClientSession> session = session_.lock();
        if (session == nullptr) {
            return Status::fromExceptionCode(
                    Status::EX_ILLEGAL_STATE,
                    "IFile cannot be used after its parent session has been destroyed.");
        }
        storage_client_session* client_session = session->get();
        if (client_session == nullptr) {
            return Status::fromStatusT(android::WOULD_BLOCK);
        }

        uint64_t size;
        storage_err result = storage_file_get_size(session->get(), file_handle_,
                                                   op_flags(), &size);
        if (result != storage_err::STORAGE_NO_ERROR) {
            return status_from_storage_err(result);
        }

        if (size > std::numeric_limits<int64_t>::max()) {
            return Status::fromExceptionCode(Status::EX_ILLEGAL_STATE,
                                             "Size would overflow");
        }
        *out = static_cast<int64_t>(size);
        return Status::ok();
    }

    Status setSize(int64_t new_size) final {
        if (access_mode_ != FileMode::WRITE_ONLY &&
            access_mode_ != FileMode::READ_WRITE) {
            return Status::fromExceptionCode(Status::EX_ILLEGAL_ARGUMENT,
                                             "File not opened for writing.");
        }
        if (new_size < 0) {
            return Status::fromExceptionCode(Status::EX_ILLEGAL_ARGUMENT,
                                             "File size must not be negative.");
        }
        std::shared_ptr<StorageClientSession> session = session_.lock();
        if (session == nullptr) {
            return Status::fromExceptionCode(
                    Status::EX_ILLEGAL_STATE,
                    "IFile cannot be used after its parent session has been destroyed.");
        }
        storage_client_session* client_session = session->get();
        if (client_session == nullptr) {
            return Status::fromStatusT(android::WOULD_BLOCK);
        }

        storage_err result = storage_file_set_size(session->get(), file_handle_,
                                                   new_size, op_flags());
        return status_from_storage_err(result);
    }

    Status rename(const std::string& new_name, CreationMode dest_create_mode) {
        if (access_mode_ != FileMode::WRITE_ONLY &&
            access_mode_ != FileMode::READ_WRITE) {
            return Status::fromExceptionCode(Status::EX_ILLEGAL_ARGUMENT,
                                             "File not opened for writing.");
        }
        std::shared_ptr<StorageClientSession> session = session_.lock();
        if (session == nullptr) {
            return Status::fromExceptionCode(
                    Status::EX_ILLEGAL_STATE,
                    "IFile cannot be used after its parent session has been destroyed.");
        }
        storage_client_session* client_session = session->get();
        if (client_session == nullptr) {
            return Status::fromStatusT(android::WOULD_BLOCK);
        }

        storage_err result = storage_file_move(
                session->get(), file_handle_, true, nullptr, 0, new_name.data(),
                new_name.size(), create_mode(dest_create_mode), op_flags());
        return status_from_storage_err(result);
    }

private:
    storage_op_flags op_flags() {
        return storage_op_flags{
                .allow_repaired = false,
                .complete_transaction = false,
                .update_checkpoint = false,
                .stage_if_checkpoint = false,
        };
    }

    std::weak_ptr<StorageClientSession> session_;
    uint32_t file_handle_;
    FileMode access_mode_;
};

class StorageSession : public BnStorageSession {
public:
    StorageSession(std::shared_ptr<StorageClientSession> session)
            : session_(std::move(session)) {}

    Status stageChangesForCommitOnAbUpdateComplete() final {
        return endTransactions(true, true);
    }

    Status commitChanges() final { return endTransactions(true, false); }
    Status abandonChanges() final { return endTransactions(false, false); }

    Status openFile(const std::string& file_name,
                    const OpenOptions& options,
                    sp<IFile>* out) final {
        storage_client_session* client_session = session_->get();
        if (client_session == nullptr) {
            return Status::fromStatusT(android::WOULD_BLOCK);
        }

        uint32_t file_handle;
        storage_err err = storage_file_open(
                client_session, file_name.data(), file_name.size(),
                create_mode(options.createMode), options.truncateOnOpen,
                storage_op_flags{
                        .allow_repaired = false,
                        .complete_transaction = false,
                        .update_checkpoint = false,
                        .stage_if_checkpoint = false,
                },
                &file_handle);
        if (err != storage_err::STORAGE_NO_ERROR) {
            return status_from_storage_err(err);
        }

        *out = sp<File>::make(session_, file_handle, options.accessMode);
        return Status::ok();
    }

    Status deleteFile(const std::string& file_name) final {
        storage_client_session* client_session = session_->get();
        if (client_session == nullptr) {
            return Status::fromStatusT(android::WOULD_BLOCK);
        }

        storage_err err = storage_file_delete(
                client_session, file_name.data(), file_name.size(),
                storage_op_flags{
                        .allow_repaired = false,
                        .complete_transaction = false,
                        .update_checkpoint = false,
                        .stage_if_checkpoint = false,
                });
        return status_from_storage_err(err);
    }

    Status renameFile(const std::string& file_name,
                      const std::string& new_name,
                      CreationMode dest_create_mode) final {
        storage_client_session* client_session = session_->get();
        if (client_session == nullptr) {
            return Status::fromStatusT(android::WOULD_BLOCK);
        }

        storage_err err = storage_file_move(
                client_session, 0, false, file_name.data(), file_name.size(),
                new_name.data(), new_name.size(), create_mode(dest_create_mode),
                storage_op_flags{
                        .allow_repaired = false,
                        .complete_transaction = false,
                        .update_checkpoint = false,
                        .stage_if_checkpoint = false,
                });
        return status_from_storage_err(err);
    }

    Status openDir(const std::string& file_name, sp<IDir>* out) final {
        if (!file_name.empty()) {
            return Status::fromExceptionCode(
                    Status::EX_ILLEGAL_ARGUMENT,
                    "Service currently only supports opening the root dir.");
        }
        if (session_->get() == nullptr) {
            return Status::fromStatusT(android::WOULD_BLOCK);
        }

        // TODO: Catch tampering?
        *out = sp<Dir>::make(session_);
        return Status::ok();
    }

private:
    Status endTransactions(bool commit_changes, bool stage_if_checkpoint) {
        storage_op_flags flags = {
                .allow_repaired = false,
                .complete_transaction = commit_changes,
                // TODO: Allow updating checkpoint
                .update_checkpoint = false,
                .stage_if_checkpoint = stage_if_checkpoint,
        };

        storage_client_session* client_session = session_->get();
        if (client_session == nullptr) {
            return Status::fromStatusT(android::WOULD_BLOCK);
        }
        storage_err result = storage_transaction_end(client_session, flags);
        return status_from_storage_err(result);
    }

    std::shared_ptr<StorageClientSession> session_;
};

class StorageService {
public:
    Status MakeSession(const Filesystem& filesystem,
                       const struct trusty_peer_id* client,
                       size_t client_len,
                       std::shared_ptr<StorageClientSession>* out) {
        Status result;

        storage_fs_reqs fs_reqs;
        result = get_reqs(filesystem, &fs_reqs);
        if (!result.isOk()) {
            return result;
        }

        storage_filesystem_type fs_type;
        result = get_fs(fs_reqs, &fs_type);
        if (!result.isOk()) {
            return result;
        }

        if (!filesystems_active_[fs_type]) {
            return Status::fromStatusT(android::WOULD_BLOCK);
        }

        /* Must not be null since filesystem is active. */
        struct fs* fs = filesystems_[fs_type];
        assert(fs != nullptr);

        result = StorageClientSession::Make(fs, &filesystems_active_[fs_type],
                                            client, client_len, fs_reqs, out);
        return result;
    }

    void DeactivateFilesystem(storage_filesystem_type fs_type) {
        if (!filesystems_active_[fs_type]) {
            // The filesystem might be still be inactive because it wasn't
            // connected when storage_aidl_enable was called, like NS-backed
            // filesystems would be before NS is available.
            return;
        }

        filesystems_active_[fs_type] = false;
    }

    void TryActivateFilesystem(struct block_device_tipc* block_devices,
                               storage_filesystem_type fs_type) {
        assert(!filesystems_active_[fs_type]);

        struct fs* fs = block_device_tipc_get_fs(block_devices, fs_type);
        if (fs == nullptr) {
            return;
        }

        if (filesystems_[fs_type] == nullptr) {
            filesystems_[fs_type] = fs;
        } else {
            assert(filesystems_[fs_type] == fs);
        }
        filesystems_active_[fs_type] = true;
    }

private:
    std::array<struct fs*, STORAGE_FILESYSTEMS_COUNT> filesystems_;
    std::array<bool, STORAGE_FILESYSTEMS_COUNT> filesystems_active_;
};

class SecureStorage : public BnSecureStorage {
public:
    SecureStorage(StorageService* service,
                  const trusty_peer_id& client,
                  size_t client_size)
            : service_(service), client_size_(client_size) {
        memcpy(&client_, &client, client_size_);
        addTrustedHalExtension(*this);
    }

    Status startSession(const Filesystem& filesystem,
                        sp<IStorageSession>* out) final {
        std::shared_ptr<StorageClientSession> session;
        Status result = service_->MakeSession(
                filesystem, &reinterpret_cast<const trusty_peer_id&>(client_),
                client_size_, &session);
        if (!result.isOk()) {
            return result;
        }

        *out = sp<StorageSession>::make(std::move(session));
        return Status::ok();
    }

private:
    StorageService* service_;
    trusty_peer_id_storage client_;
    size_t client_size_;
};

class HandoverService : public BnTrustedServicesHandover {
public:
    HandoverService(sp<RpcServerTrusty> trusted_server)
            : trusted_server_(std::move(trusted_server)) {}

    Status handoverConnection(const ParcelFileDescriptor& fd,
                              int64_t client_seq_num) {
        int rc = dup(fd.get());
        if (rc < 0) {
            SS_ERR("Failed (%d) to dup handed-over fd %d\n", rc, fd.get());
            return Status::fromExceptionCode(
                    Status::EX_ILLEGAL_STATE,
                    "Could not dup incoming ParcelFileDescriptor.");
        }
        handle_t dup_fd = rc;

        struct trusty_peer_id_sequence_id client = {
                .kind = TRUSTY_PEER_ID_KIND_SEQUENCE_ID,
                .id = client_seq_num,
        };

        status_t status = trusted_server_->queueConnect(
                unique_fd(dup_fd),
                reinterpret_cast<const trusty_peer_id&>(client),
                sizeof(client));
        return Status::fromStatusT(status);
    }

private:
    sp<RpcServerTrusty> trusted_server_;
};

}  // namespace
}  // namespace storage_service

struct storage_service_aidl_context_inner {
    sp<RpcServerTrusty> aidl_srv;
    sp<RpcServerTrusty> handover_srv;
    storage_service::StorageService service;
};

int storage_aidl_create_service(struct storage_service_aidl_context* ctx,
                                struct tipc_hset* hset) {
    auto result = std::make_unique<storage_service_aidl_context_inner>();
    auto& service = result->service;

    auto port_acl =
            RpcServerTrusty::PortAcl{.flags = storage_service::kAclFlags};
    auto aidl_srv = RpcServerTrusty::make(
            hset, STORAGE_ISECURE_STORAGE_PORT,
            std::make_shared<const RpcServerTrusty::PortAcl>(port_acl),
            storage_service::kMaxBufferSize, STORAGE_SERVICE_BINDER_TIPC_QUEUE_LEN);
    if (aidl_srv == nullptr) {
        return EXIT_FAILURE;
    }

    aidl_srv->setPerSessionRootObject([&service](wp<RpcSession> session,
                                                 const trusty_peer_id& client,
                                                 size_t client_len)
                                              -> sp<storage_service::
                                                            SecureStorage> {
        switch (client.kind) {
        case TRUSTY_PEER_ID_KIND_UUID:
            if (client_len != sizeof(trusty_peer_id_uuid)) {
                SS_ERR("Creating binder root object, but uuid-type peer had unexpected "
                       "size %zu (expected %zu)\n",
                       client_len, sizeof(trusty_peer_id_uuid));
                return nullptr;
            }

            return sp<storage_service::SecureStorage>::make(
                    &service, client, sizeof(trusty_peer_id_uuid));
        case TRUSTY_PEER_ID_KIND_SEQUENCE_ID:
            if (client_len != sizeof(trusty_peer_id_sequence_id)) {
                SS_ERR("Creating binder root object, but seqid-type peer had unexpected "
                       "size %zu (expected %zu)\n",
                       client_len, sizeof(trusty_peer_id_sequence_id));
                return nullptr;
            }

            return sp<storage_service::SecureStorage>::make(
                    &service, client, sizeof(trusty_peer_id_sequence_id));
        default:
            SS_ERR("Creating binder root object, but client had unexpected kind %" PRIx64
                   " (expected one of {%" PRIx64 ", %" PRIx64 ")\n",
                   client.kind, TRUSTY_PEER_ID_KIND_UUID,
                   TRUSTY_PEER_ID_KIND_SEQUENCE_ID);
            return nullptr;
        }
    });

    auto authmgr_uuid = uuid_t{.time_low = 0xf4768956,
                               .time_mid = 0x62d9,
                               .time_hi_and_version = 0x4904,
                               .clock_seq_and_node = {0x95, 0x12, 0x86, 0xdf,
                                                      0x36, 0x0d, 0x8d, 0x50}};
    auto handover_port_acl = RpcServerTrusty::PortAcl{
            .flags = storage_service::kAclFlags, .uuids = {authmgr_uuid}};
    auto handover_srv = RpcServerTrusty::make(
            hset, STORAGE_ISECURE_STORAGE_HANDOVER_PORT,
            std::make_shared<const RpcServerTrusty::PortAcl>(handover_port_acl),
            storage_service::kMaxBufferSize,
            STORAGE_SERVICE_BINDER_TIPC_QUEUE_LEN);
    if (handover_srv == nullptr) {
        return EXIT_FAILURE;
    }

    handover_srv->setPerSessionRootObject(
            [aidl_srv](
                    wp<RpcSession> session, const trusty_peer_id& peer,
                    size_t peer_len) -> sp<storage_service::HandoverService> {
                return sp<storage_service::HandoverService>::make(
                        std::move(aidl_srv));
            });

    result->aidl_srv = std::move(aidl_srv);
    result->handover_srv = std::move(handover_srv);

    // Caller now owns underlying storage_service_aidl_context
    ctx->inner = result.release();
    return EXIT_SUCCESS;
}

void storage_aidl_destroy_service(struct storage_service_aidl_context* ctx) {
    delete ctx->inner;
}

void storage_aidl_enable(struct storage_service_aidl_context* self,
                         struct block_device_tipc* block_devices) {
    storage_service::StorageService& service = self->inner->service;
    service.TryActivateFilesystem(block_devices, STORAGE_TP);
    service.TryActivateFilesystem(block_devices, STORAGE_TDEA);
    service.TryActivateFilesystem(block_devices, STORAGE_TD);
    service.TryActivateFilesystem(block_devices, STORAGE_TDP);
    service.TryActivateFilesystem(block_devices, STORAGE_NSP);
}

void storage_aidl_disable(struct storage_service_aidl_context* self) {
    storage_service::StorageService& service = self->inner->service;
    service.DeactivateFilesystem(STORAGE_NSP);
    service.DeactivateFilesystem(STORAGE_TDP);
    service.DeactivateFilesystem(STORAGE_TD);
    service.DeactivateFilesystem(STORAGE_TDEA);
    service.DeactivateFilesystem(STORAGE_TP);
}
