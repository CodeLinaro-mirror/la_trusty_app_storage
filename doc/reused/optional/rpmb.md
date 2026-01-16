# Porting Guide for `rpmb.c`

## File Overview

`rpmb.c` implements the RPMB protocol layer. It is responsible for framing RPMB requests, parsing responses, calculating MACs to ensure data integrity and authenticity, and managing the write counter to prevent replay attacks. It serves as the middleware between the higher-level storage logic and the low-level RPMB hardware driver.

## Reusability

This file is designed to be highly reusable for any TEE OS that utilizes an RPMB partition for its secure storage solution. The logic is self-contained and exposes the necessary functions through `rpmb.h`. No direct modifications to this file should be necessary, provided that its dependencies are met.

## Dependencies

TEE providers must supply implementations for the following external dependencies to integrate `rpmb.c`.

### `rpmb_send()`

This function is provided by `tipc_ns.c`, which is designed to be reusable. It handles the transmission of raw RPMB frames to the non-secure world. TEE providers can reuse this implementation by following the porting guide at `doc/modified/tipc_ns.md`.

### `error_reporting.h`

This header is used to report specific RPMB failure events for monitoring and debugging. Partners should provide a header file at `error_reporting.h` and implement the functions it declares, such as `error_report_rpmb_mac_mismatch()` and `error_report_rpmb_counter_read_failure()`. If detailed error metrics are not required, these functions can be ignored with `STORAGE_ENABLE_ERROR_REPORTING := false` but it would be good for partners to enable error reporting.

## Modifications

`STORAGE_RPMB_PROTOCOL` must be set when compiling this to specify if the device is using the MMC or UFS variant of the rpmb protocol.

No source code modifications are expected within `rpmb.c` itself. All platform-specific interactions are handled through the dependency layer described above.
