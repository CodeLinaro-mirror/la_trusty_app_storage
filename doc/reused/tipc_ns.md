# `tipc_ns.c` Porting Guide

This document outlines the dependencies of `tipc_ns.c` and provides guidance for partners integrating this file into a non-Trusty TEE OS.

The `tipc_ns.c` file provides the low-level client functions for communicating with the non-secure world `StorageProxyDaemon`. It is responsible for serializing requests into messages, sending them, and deserializing the responses. This file is the fundamental IPC bridge for non-RPMB storage operations.

## Top-Level Function and Dependency Analysis

The functions in this file are wrappers that construct request messages and call a single function, `sync_ipc_send_msg`, to handle the IPC transaction. This design abstracts the underlying IPC mechanism, allowing `tipc_ns.c` to be highly portable.

### Key Dependencies

*   **`ipc.h`**: This is the primary dependency. All functions in `tipc_ns.c` rely on the `sync_ipc_send_msg` function declared in this header. The implementation of this function is in `ipc.c`.
*   **`interface/storage/storage.h`**: This header defines the command (`enum storage_cmd`) and message structures (e.g., `struct storage_file_open_req`) for the communication protocol. This header is **reusable** and defines the contract that the partner's implementation must adhere to.

## Porting Guidance for Partners

*   **To Reuse (No Changes Required):**
    *   The **entire `tipc_ns.c` file can be reused without modification**. It contains the logic for message serialization/deserialization which is independent of the underlying TEE OS.
    *   The header `tipc_ns.h` should also be reused, as it defines the API contract used by `block_device_tipc.c`.

*   **To Re-implement:**
    *   Partners **must provide their own implementation of `ipc.c`**. This file must implement the `sync_ipc_send_msg` function signature found in `ipc.h` using the partner TEE OS's native IPC primitives. The existing `ipc.c` can be used as a reference for how to handle the `iovec` arrays for requests and responses.

*   **To Retain:**
    *   The protocol definition header `interface/storage/storage.h` **must** be reused to ensure the on-the-wire format is compatible with the `StorageProxyDaemon`.

In summary, `tipc_ns.c` is a portable component. Partners should focus their efforts on re-implementing `ipc.c` to adapt the storage stack to their TEE OS.
