# `client.c` Dependencies on Trusty-specific Headers

This document outlines the dependencies of `client.c` on various Trusty-specific
headers. The goal is to provide guidance for partners integrating this file into
a non-Trusty TEE OS.

The `client.c` file is responsible for handling the business logic of the
storage service. It manages client sessions, enforces file access control by
creating per-client paths, and translates high-level file operations into
transactions on the underlying filesystem.

## Top-Level Function and Dependency Analysis

The core logic within `client.c` is largely portable. However, it has two key
dependencies on the Trusty environment for security-critical features: client
identification and controlling when filesystem checkpoints can be modified.

### Dependency 1: Client Identification (`uapi/trusty_peer_id.h`)

The service guarantees isolation between different clients by creating a unique
directory for each one. This mechanism relies on Trusty's client identification
system.

*   **APIs Re-Used (via `client.h` and `client_session.h`):**

    *   `struct trusty_peer_id`: A generic container for a client's ID that
        supports unique identifiers of any length. Partners are expected to use
        this structure to publish their own client identification data.

*   **APIs Reserved for Trusty:**

    *   `struct trusty_peer_id_uuid`: A specific client ID type for clients
        identified by a UUID. This is only required by Trusty to support local
        clients and is not expected to be reused by partners.
    *   `TRUSTY_PEER_ID_KIND_UUID`: A constant to check if the client ID is of
        the UUID type. This constant is being used by `client.c` to support the
        trusty-specific UUID types. Partner shall make sure to **not** reuse the
        same "kind" value for their own UUID.

    TODO (b/474070282): The use of the `TRUSTY_PEER_ID_KIND_UUID` constant in
    `client.c` should be protected by a Trusty-only build variable. This will
    allow partners to reuse the kind value for their own UUIDs.

*   **Used in Functions:**

    *   **`storage_client_session_init`**: This function is called for each new
        client. It takes the client's `trusty_peer_id` and stores it within the
        `storage_client_session` structure.
    *   **Internal `get_path` function**: This critical internal function is
        called by almost all file operations (`storage_file_open`,
        `storage_file_delete`, `storage_file_move`, `storage_file_list`). It
        takes the client ID stored in the session and uses it to construct a
        unique path prefix (e.g., `a1b2c3d4/.../`). This ensures that a client
        can only access files within its own sandboxed directory.

*   **Porting Guidance for Partners:**

    *   **Re-use**: The partner TEE OS must have a reliable way to uniquely
        identify the calling application and pass its unique identifier into the
        `trusty_peer_id` structure. If this is done, the `get_path` function can
        be reused without modification. This approach is highly recommended
        because the correctness of `get_path` is critical for the secure storage
        **isolation** model.

### Dependency 2: System Provisioning State (`lib/system_state/system_state.h`)

The storage service allows creating filesystem checkpoints, which is a
privileged operation that should only be allowed when the device is being
initially set up or provisioned.

*   **API Used:**

    *   `system_state_provisioning_allowed()`: This function returns `true` if
        the device is in a state where provisioning is allowed.

*   **Used in Functions:**

    *   This function is called by the internal `checkpoint_update_allowed`
        helper. This helper is, in turn, used by the
        `assert_checkpoint_flag_valid` function, which is invoked by nearly
        every top-level API that can modify the filesystem state, including:
        *   `storage_transaction_end`
        *   `storage_file_delete`
        *   `storage_file_move`
        *   `storage_file_open`
        *   `storage_file_close`
        *   `storage_file_set_size`
        *   `storage_file_write`

*   **Porting Guidance for Partners:**

    *   **Re-implement**: The partner TEE OS must provide its own implementation
        of the `system_state_provisioning_allowed()` function. This function
        should return `true` only when the device is in a secure provisioning
        state (e.g., during factory setup) and `false` otherwise. If this
        feature is not needed, the function can be stubbed to always return
        `false`, which will safely disable the ability for any client to create
        or modify checkpoints.
