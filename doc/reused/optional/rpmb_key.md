# Porting Guide for `rpmb_key.c`

## File Overview

`rpmb_key.c` is responsible for the management of the RPMB authentication key. Its primary roles are to derive a unique key from a hardware source, provision this key to the RPMB partition for the first time, and securely re-derive it on subsequent boots to establish a session.

## Reusability

This file is largely reusable for TEE providers who choose the RPMB-enabled configuration. The logic is abstracted from the underlying hardware through a set of well-defined dependencies.

## Dependencies

To use `rpmb_key.c` without modification, TEE providers must supply implementations for the following Trusty-specific libraries. These are typically provided in a "mock" include path as recommended in the main porting guide.

### `lib/lib/hwkey/hwkey.h`

This is the most important dependency for `rpmb_key.c`. The file relies on the `hwkey_derive()` function to generate the RPMB key from a device-unique hardware key. Partners must provide a library that implements the `hwkey` API to interface with their specific key derivation hardware or service.

### `lib/system_state/system_state.h`

This header is used to check if the device is in a state that allows provisioning. `rpmb_key.c` calls `system_state_provisioning_allowed()` before attempting to program the RPMB key for the first time. The TEE provider must implement this function to return `true` only when the device is in a secure, factory-like state.

## Modifications

No direct source code modifications are expected within `rpmb_key.c`. Its behavior is customized by providing the platform-specific implementations of its dependencies.
