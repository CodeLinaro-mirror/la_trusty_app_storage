# Secure Storage Porting Guide

This document describes the recommended approach for a TEE provider to leverage
from the Trusty Secure Storage.

This guide also outlines ongoing refactoring efforts aimed at improving partner
integration with Trusty Secure Storage, with a description of the work in
progress. The porting guide will be updated as the refactoring tasks are
completed.

## 1. Secure Storage Overview

The Trusty Secure Storage solution combines:

-   the **Secure Storage TA**, integrated in a Trustzone TEE or in an AVF pVM,
    maintained in this current repository `trusty/user/app/storage`, see
    [Secure Storage README](../README.md)

-   the **Secure Storage Proxy Daemon**, the peer Android user-space daemon,
    maintained at `system/core/trusty/storage/proxy`.

The Secure Storage TA exposes the **ISecureStorage** interface, a standardized
interface for remote clients like those in AVF pVMs, maintained at
`hardware/interfaces/security/see/storage`.

This secure storage solution offers the following features:

*   **Security**:

    *   **Confidentiality**: Achieved through AES128 block encryption.

    *   **Integrity**: Ensured by a B+Tree where each block includes HMACs of
        its children.

    *   **Replay-Protection**: Implemented by storing the file system superblock
        or superblock-macs in replay-protected storage such as RPMB or Secure
        Element.

        *   The default Replay-Protection option is called "Tamper-Detect".

        *   A superior Replay Protection option is called
            "Tamper-Proof-At-Rest" - this option is optional and not all devices
            are expected to support.

*   **File System**:

    *   **Atomicity**: Achieved through a copy-on-write approach.

    *   **Isolation**: Guarantees that applications using the storage service
        cannot affect the data assets of other applications.

*   **Persistence**:

    The Secure Storage TA can be configured to expose:

    *   A file system **persisting** Factory Reset, following same lifecycle as
        the Android **persist** partition.

    *   A file system being **erased** on Factory Reset, following same
        lifecycle as the Android **data** partition.

*   **Availability**:

    The Secure Storage TA can be configured to expose an **early-available**
    file system, available before the Android data partition is available. This
    is typically necessary for storing the
    [File Based Encryption](https://source.android.com/docs/security/features/encryption#file-based)
    keys.

## 2. Configuration of Supported File Systems

It is expected that an Android Device exposes at least two file systems:

-   **Non-Persistent File System**: Required by most TAs

    -   MUST HAVE: Persistent is False
    -   MUST HAVE AT MINIMUM: Tamper-Detect
    -   OPTIONAL: Early-Availability
    -   This file system, with a replay protection of Tamper-Detect, and
        Early-Availability disabled, is configured by Secure Storage TA by
        default.

-   **Persistent File System**: Required for FBE support and any TA with
    calibration data

    -   MUST HAVE: Persistent is True
    -   MUST HAVE AT MINIMUM: Tamper-Detect
    -   MUST HAVE: Early-Availability
    -   This file system, with the a replay protection of Tamper-Detect, and
        Early-Availability enabled, is configured by Secure Storage TA with:

        -   `STORAGE_HAS_RPMB := true`

        -   or

            -   (`STORAGE_HAS_RPMB := false`
            -   and `STORAGE_HAS_FS_TDP := true`
            -   and `STORAGE_USE_EARLY_TDP := true`)

-   As per Android 17 requirements, File Systems with stronger Rollback
    Protection (**Tamper-Proof At Rest**) are only Nice-To-Have. The Secure
    Storage TA easily supports below configuration but it is only optional to
    enable.

    -   Persistent is True
    -   Tamper-Proof at Rest
    -   Early-Availability
    -   Configured with:
        -   `STORAGE_HAS_RPMB := true`
    -   Important: when `STORAGE_HAS_RPMB := false`, Tamper-Proof at Rest is not
        supported.

## 3. Device Integration Options

The Secure Storage comes with two integration options:

1.  **RPMB-Enabled Configuration**: For devices utilizing RPMB, 256 bytes of
    superblocks per filesystem are stored directly within the RPMB partition
    (see Figure 1).

    -   Build Flags:

        -   `STORAGE_HAS_RPMB := true`

        -   combined with the preferred option `WITH_HKDF_RPMB_KEY := true`,
            where the RPMB key is derived from a seed stored in RPMB.

    -   Requirements: This mode assumes the Secure Storage TA has exclusive
        ownership of the physical RPMB partition via the Storage Proxy Daemon.
        In this setup, the TA manages the provisioning of the RPMB
        authentication key. If your architecture requires shared access or a
        different key management scheme, use the "Custom HW-backed Replay Protection" option
        instead.

2.  **Custom HW-Backed Replay Protection**: For devices using alternative
    hardware-backed protection, a 17-byte superblock MAC is stored per
    filesystem (see Figure 2).

    -   Build Flags:

        -   `STORAGE_HAS_RPMB := false`

        -   combined with the below two flags to support the Android mandatory
            file systems:

            -   and `STORAGE_HAS_FS_TDP := true`
            -   and `STORAGE_USE_EARLY_TDP := true`

    -   `STORAGE_EXTERNAL_SUPER_BLOCK_MAC`: Must be set to the name of the
        static library that implements the `super_block_mac_device` interface.

Figure 1. Trusty Secure Storage solution with RPMB configuration
![](./SecureStorageRefImpl-mode-super_block.png)

Figure 2. Trusty Secure Storage solution on custom HW-backed Replay Protection
![](./SecureStorageRefImpl-mode-super_block_mac.png)

## 4. Secure Storage Build Options

The Secure Storage TA is configured through a set of build variables defined in
Makefiles. TEE providers should familiarize themselves with these options to
tailor the storage solution to their specific hardware and security
requirements.

### 4.1. Recommended Configuration Files

Two key files provide the recommended default configurations:

*   **`default_storage_flags.mk`**: This file defines the default values for all
    the main feature flags. It is the primary file for configuring the TA's
    behavior. TEE providers can override these variables in their
    device-specific build configuration.

    -   TODO(b/472317374): evolve `default_storage_flags.mk` to support storage
        profiles (legacy and android17 rpmb and custom HW-backed replay
        protection) for easier direct reuse by partners.

*   **`common.mk`**: This file defines the lists of common source files
    (`STORAGE_COMMON_SRCS` and `STORAGE_COMMON_TIPC_SRCS`) that make up the core
    of the Secure Storage TA. Partners will need to modify this file to
    substitute their own versions of the source files listed in the "Modified
    files" and "Re-implemented files" sections below.

    Few refactoring being worked out by the Trusty team to make this makefile
    more readily usable by the partners:

    -   TODO(b/472319039): do not mandate the legacy TIPC interface (remove
        client_tipc.c and tipc_service.c for mandated list of source files)
    -   TODO(b/472318544): `common.mk` shall be evolved to group source filesin
        a way that clearly conveys which files are expected to be reused,
        modified or fully implemented by the partners.

### 4.2. Key Build Variables

Below is a description of the most important build variables found in
`default_storage_flags.mk`:

*   `STORAGE_HAS_RPMB`: (Default: `true`) This is the primary flag to control
    the replay-protection mechanism.

    *   Set to `true` for the **RPMB-Enabled Configuration**. In this mode,
        superblocks are stored directly in the RPMB partition.
    *   Set to `false` for the **Custom HW-Backed Replay Protection** mode. When
        this is `false`, `STORAGE_EXTERNAL_SUPER_BLOCK_MAC` must be set.

*   `STORAGE_EXTERNAL_SUPER_BLOCK_MAC`: (Default: empty) When `STORAGE_HAS_RPMB`
    is `false`, this variable must be set to the name of the static library that
    implements the `super_block_mac_device` interface.

*   `STORAGE_HAS_FS_TDP`: (Default: `false`) Set to `true` to enable a dedicated
    persistent file system that is **not** erased on factory reset
    (Tamper-Detect Persistent). This also requires using the
    `--file_storage_mapping_no_link` storageproxyd argument (see example in
    `system/core/trusty/storage/proxy/README.md`) This is a common requirement
    for storing FBE keys.

*   `STORAGE_USE_EARLY_TDP`: (Default: `false`) Set to `true` to make the TDP
    file system available early in the boot process. This requires
    `STORAGE_HAS_FS_TDP` to also be `true`.

*   `STORAGE_AIDL_ENABLED`: (Default: `false`) Controls whether the
    ISecureStorage AIDL interface is exposed by the TA. Expected to be set to
    `true`.

*   `WITH_HKDF_RPMB_KEY`: (Default: `false`) When `true`, the RPMB key is
    derived from a seed stored in the RPMB partition itself. When `false`, the
    key is expected to be provided by a hardware key slot.

*   `STORAGE_RPMB_PROTOCOL`: (Default: `MMC`) Specifies the protocol to use for
    RPMB communication. Can be set to `UFS`.

*   `STORAGE_SUPPORT_STAGE_DURING_UDC` (Default: `false`) Controls whether
    clients can pass the `STORAGE_MSG_FLAG_STAGE_IF_CHECKPOINT` flag. The flag
    allows writes during userdata checkpointing to be staged to be committed
    after the UDC completes. Defaults to `false` for backwards-compatibility
    reasons, but expected to be set to `true`. Leaving `false` can cause bugs
    during OTA update rollback; see `default_storage_flags.mk` for more info.

## 5. Porting Recommendation per Source File

This section describes the recommended approach to port the Trusty Secure
Storage to another TEE OS.

### 5.1. Mock include path

A recommended strategy for porting the Secure Storage TA is to create a "mock"
include directory that mirrors the directory structure of the Trusty-specific
headers by providing their own implementations of the necessary types, macros,
and functions.

A similar approach is used by the Trusty team to build and test components in
isolation, as seen in `frameworks/native/libs/binder/trusty/include_mock`.

Partners should create a similar directory structure in their build environment
and add it to their include path. The following sections detail the headers and
their contents that need to be implemented.

### 5.2. Generic Platform macros

The headers `<lk/compiler.h>` and `<lk/list.h>` provide generic compiler macros
and list manipulation functions. These macros and functions should be ported and
these headers be included as part of the mock include path approach.

*   **Macros**: Partners can often use a standard implementation of these.

    *   `containerof`: Used in `proxy.c`, `client_tipc.c`, `super.c`, and
        `file.c`. A macro to get the containing struct from a pointer to a
        member.
    *   `STATIC_ASSERT`: Used in `block_device_tipc.c`, `crypt.c`, and
        `super.c`.
    *   `__BEGIN_CDECLS`: Used in `aidl_service.h`, `block_device_tipc.h`,
        `client.h`, and `crypt.h`.
    *   `__END_CDECLS`: Used in `aidl_service.h`, `block_device_tipc.h`,
        `client.h`, and `crypt.h`.

    Below macros are possibly not required to be ported since `main.c` is
    expected to be fully re-implemented by partners:

    *   `IS_ERR`: Used in `main.c`.
    *   `PTR_ERR`: Used in `main.c`.

    *   `__UNUSED`: Not directly used in any of the C files.

### 5.3. Logging macros

The header `trusty_log.h` provides logging macros. These macros should be ported
and this header be included as part of the mock include path approach.

*   **Macros**:
    *   `TLOGE`, `TLOGI`, `TLOGD`, `TLOGW`: Logging macros for different log
        levels. Partners should redefine these to use their TEE OS's logging
        facility.

### 5.4. TIPC Mock header

The headers `lib/tipc/tipc.h` and `lib/tipc/tipc_srv.h` are included in many
places, but they can largely be mocked as done in
`frameworks/native/libs/binder/trusty/include_mock`, since none of their
functions are expected to be reused by the TEE OS provider.

Below types should simply be ignored and functions be mocked:

*   **Types**:
    *   `struct tipc_hset`: A handle set for the TIPC event loop.
*   **Functions**:
    *   `tipc_hset_create()`: Creates a new handle set.
    *   `tipc_run_event_loop()`: Starts the event loop.
    *   `ipc_port_create()`: (from `ipc.h`, but related) Creates a new IPC port.
    *   `ipc_port_destroy()`: (from `ipc.h`, but related) Destroys an IPC port.

Note that the TEE OS partner is expected to provide their own implementation of
an IPC channel, as described in the section
[5.9. IPC Channel and Session Handles](#5_9_ipc-channel-and-session-handles).

### 5.5. HWKey derivation API

The header `lib/lib/hwkey/hwkey.h` is used by `proxy.c` for key derivation.
Partners shall provide implementation of below functions.

*   **Types**:
    *   `hwkey_session_t`: A handle to the hardware key session.
*   **Functions**:
    *   `hwkey_open()`: Opens a session to the hardware key service.
    *   `hwkey_close()`: Closes a session.
    *   `hwkey_derive()`: Derives a key from a hardware-unique key used for
        Storage encryption and optionally for RPMB authentication key (when
        `WITH_HKDF_RPMB_KEY` is true, which is the preferred approach).
    *   `hwkey_get_keyslot_data()`: Retrieves a key from a named slot. Only used
        when HAS_RPMB is true and `WITH_HKDF_RPMB_KEY` is false.

### 5.6. Provisioning Allowed State

The header `lib/system_state/system_state.h` is used by `block_device_tipc.c`,
`client.c`, `rpmb_key.c`, and `super.c` to check the device's provisioning
state. Partners shall provide implementation of below function.

*   **Functions**:
    *   `system_state_provisioning_allowed()`: Returns `true` if the device is
        in a state where provisioning is allowed.

### 5.7. Crypto library

`crypt.c`: The implementation of the cryptographic operations, using boringssl,
can be reused. However if boringssl is not a desired cryptographic provider,
`crypt.c` can be re-implemented by the TEE OS provider.

### 5.8. Client Identification

The header `uapi/trusty_peer_id.h` defines unique identifier structures allowing
the storage TA to implement client isolation. The file `client.c` heavily relies
on its structures to create a unique directory for each client, as described in
[client reuse guide](./reused/client.md).

*   **APIs Re-Used (via `client.h` and `client_session.h`):**

    *   `struct trusty_peer_id`: A generic container for a client's ID that
        supports unique identifiers of any length. Partners are expected to use
        this structure to publish their own client identification data.

    *   `struct trusty_peer_id_uuid`: A specific client ID type for clients
        identified by a UUID. This might be used by partners if their TEE OS
        uses UUID to identify TAs. However partners shall **not** reuse
        `TRUSTY_PEER_ID_KIND_UUID` which is reserved for Trusty (see below).

*   **APIs Reserved for Trusty:**

    *   `TRUSTY_PEER_ID_KIND_UUID`: A constant to identify a client ID as a
        UUID. This value is reserved for Trusty and is used in `client.c` to
        activate a non-portable legacy code path for handling Trusty-specific
        UUIDs. Partners must avoid using this "kind" value for their own UUID
        types.

### 5.9. IPC Channel and Session Handles

The header `trusty_ipc.h` defines a low-level `handle_t` structure which is
expected to be used to reference IPC channel and client sessions. If partners
can map their own handles to a simple typedef, they should define below types in
their own flavor of `trusty_ipc.h` and can then reuse most of the IPC and
Session data types for minimized code changes.

*   **Reused Types**:

    *   `handle_t`: A handle to an IPC channel or port, to be defined as a
        typedef (e.g. `typedef int handle_t;`), such as what is done in the mock
        example at
        `frameworks/native/libs/binder/trusty/include_mock/trusty_ipc.h`.

*   **Mocked Types**:

    *   `uuid_t`: A universally unique identifier.
    *   `uevent_t`: An event structure for the event loop.

*   **Ignored Macros**:

    *   `IPC_PORT_ALLOW_TA_CONNECT`, `IPC_PORT_ALLOW_NS_CONNECT`: Flags for port
        creation.

*   **stubbed Functions**:

    *   Partners will need to provide stub implementations for the various IPC
        functions if they are not directly implementing the TIPC event loop
        (e.g., `connect`, `accept`, `wait_any`, `send_msg`, etc.).

### 5.10. TEE OS-specific IPC

The header `ipc.h` defines the`sync_ipc_send_msg`function, which is used
by`tipc_ns.c` to communicate with the non-secure world. Other functions and
types (currently used by `main.c`) can simply be ignored as they won't be used.

The file `ipc.c` provide the implementation of the `sync_ipc_send_msg`function.
Partners need to re-implement this file using their TEE OS's IPC mechanism.

TODO(b/474069776): refactor `ipc.h` to keep only `sync_ipc_send_msg` in the
reused header, move the trusty event-loop specifics into a non reused header.

### 5.11. RpcServer extension

`aidl_service.cpp` uses `RpcServerTrusty`, a Trusty-specific extension of the
generic `RpcServer` from `libbinder`. Partners are expected to replace with
their own implementation of `RpcServerTrusty`, while maintaining the existing
method signatures, allowing to support connections from both remote clients
(e.g. pVMs) or local clients (AuthMgrBE). Following this approach will enable
partners to fully reuse `aidl_service.cpp` - see
[aidl_service porting guide](./modified/aidl_service.md) for details.

### 5.12. Main

`main.c`: The main entry point for the TA. It needs to be re-implemented with
the partner's TEE OS IPC and event loop mechanism.

## 6. Reused files

The recommended approach for TEE providers is to reuse all source files listed
here. The files are presented in two groups.

The first group is the set of files that are already well decoupled from the
Trusty OS - for instance already tested via host tests and should not lead to
any integration issues.

-   block_allocator.c
-   block_cache.c
-   block_mac.c
-   block_map.c
-   block_set.c
-   block_tree.c
-   checkpoint.c
-   file.c
-   super.c
-   transaction.c

The following files are also reusable, but depend on Trusty headers. Before
reusing them, the TEE OS solution must provide implementations for these
headers, following the guidance provided for each file below.

*   `client.c`: Handles the client's requests of the storage service. See
    [client reuse guide](./reused/client.md).

*   `block_device_tipc.c`: Implements the `block_device.h` interface. It acts as
    a client to a proxy service running in the non-secure world (like the
    `StorageProxyDaemon`). See
    [block_device_tipc reuse guide](./reused/block_device_tipc.md).

*   `tipc_ns.c`: Provides the low-level client functions for communicating with
    the non-secure world `StorageProxyDaemon`. See
    [tipc_ns reuse guide](./reused/tipc_ns.md).

### 6.1. Optionally reused files

1.  **RPMB-Enabled Configuration**: when choosing to use the RPMB-enabled
    configuration (`STORAGE_HAS_RPMB := true`), below files shall also be
    reused:

*   `rpmb.c`: See [rpmb reused guide](./reused/optional/rpmb.md).
*   `rpmb_key.c`: See [rpmb_key reuse guide](./reused/optional/rpmb_key.md).

1.  **Custom HW-Backed Replay Protection**: when choosing to use the Custom
    HW_Backed Replay Protection (`STORAGE_HAS_RPMB := false`), an implementation
    of the API
    [super_block_mac_device.h](./lib_internal/include/storage_internal/super_block_mac_device.h)
    shall be provided. See (Super Block MAC)[#SuperBlockMAC] section.

## 7. Modified files

These files are largely reusable but require modifications to remove
Trusty-specific dependencies. The referenced bugs are meant to make these files
fully reusable for easier long term maintenance. The porting guide will be
updated when the bugs are fixed.

*   `aidl_service.cpp`: The main AIDL service implementation. See
    [aidl_service porting guide](./modified/aidl_service.md):

    TODO(b/474132122): will allow `aidl_service.cpp` to be reused without
    modifications.

*   `proxy.c`: Handles connection from `storaged`. See
    [proxy porting guide](./modified/proxy.md):

    TODO(b/472319039): will allow `proxy.c` to be reused without modifications.
