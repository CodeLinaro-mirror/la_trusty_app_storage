# `block_device_tipc.c` Dependencies on Trusty-specific Headers

This document outlines the dependencies of `block_device_tipc.c` on various
Trusty-specific headers, broken down by two primary build configurations. The
goal is to provide guidance for partners integrating this file into a non-Trusty
TEE OS.

The `block_device_tipc.c` file implements the `block_device.h` interface. It
acts as a client to a proxy service running in the non-secure world (like the
`StorageProxyDaemon`), communicating over TIPC. Partners are expected to reuse
this implementation, given their TEE OS provides a few dependencies, as
described below.

--------------------------------------------------------------------------------

## Configuration 1: RPMB-Enabled Replay Protection

**(When `HAS_RPMB` is defined)**

In this configuration, the device's RPMB (Replay Protected Memory Block) is used
for storing filesystem superblocks, providing standardised hw-backed replay
protection.

The initialization function sets up both RPMB-backed block devices (for
superblocks and tamper-proof storage) and non-secure file-backed block devices
(for data).

*   **Dependencies:**

    *   **`rpmb.h`**:

        *   `rpmb_init`, `rpmb_uninit`: Manages the RPMB state.
        *   `rpmb_read`, `rpmb_write`: Encapsulates the serialised messages for
            reading from and writing to the RPMB partition via the non-secure
            proxy. This dependency is expected to be reused as is, as described
            in (rpmb reuse guide)[./optional/rpmb.md].

    *   **`rpmb_key.h`**:

        *   `rpmb_key_init`: Manages the provisioning and use of the RPMB
            authentication key. This dependency is expected to be reused as is,
            as described in (rpmb_key reuse guide)[./optional/rpmb_key.md].

    *   **`tipc_ns.h`**:

        *   `ns_open_file`, `ns_get_max_size`, `ns_read_pos`, `ns_write_pos`:
            These are essential for all communication with the non-secure proxy
            to read and write the filesystem data blocks. The `tipc_ns.c`
            implementation can be reused, as described in
            [tipc_ns reuse guide](./tipc_ns.md).

    *   **`lib/tipc/tipc.h`**: Provides the basic types (`handle_t`) and API for
        the TIPC protocol used by `tipc_ns.h`. This dependency can be reused,
        assuming the partner provides a mock implementation of this (and other)
        Trusty headers, as described in the porting guide's section
        [Trusty Header Mocking](../porting_guide.md#HeaderMock).

    *   **`lib/system_state/system_state.h`**:

        *   `system_state_provisioning_allowed()`: Used in `init_tdp_fs` to
            decide whether to automatically create a filesystem checkpoint.This
            dependency can be reused, assuming the partner provides an
            implementation of system_state_provisioning_allowed() as described
            in the porting guide's section
            [Provisioning State](../porting_guide.md#ProvisioningState).

--------------------------------------------------------------------------------

## Configuration 2: Custom Hardware-Backed Replay Protection

**(When `STORAGE_EXTERNAL_SUPER_BLOCK_MAC` is defined and `HAS_RPMB` is not
defined)**

In this configuration, the replay protection for filesystem superblocks is
handled by an external, hardware-backed mechanism provided by the partner,
rather than using RPMB.

The initialization function sets up block devices backed by files in the
non-secure world. The replay-protected superblock MACs are managed by an
external library.

*   **Dependencies:**
    *   **External Super Block MAC Library**: The primary dependency is on an
        external library that provides implementations for
        `super_block_mac_dev_td` and `super_block_mac_dev_tdp`. These are of
        type `struct super_block_mac_device`. The partner shall implement the
        library providing these symbols, as described in the porting guide's
        section [Super Block MAC](../porting_guide.md#SuperBlockMac).

Other dependencies to be ported are already covered in Configuration 1:

*   **`tipc_ns.h`**

*   **`lib/system_state/system_state.h`**

*   **`lib/tipc/tipc.h`**
