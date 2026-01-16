# `aidl_service.cpp` Porting Guide

The `aidl_service.cpp` file implements the `ISecureStorage` AIDL interface,
which is the primary interface for clients of the Secure Storage TA. TEE
providers can reuse most of this file. For long-term maintainability of the
`aidl_service`, it is recommended to follow the approach described below.

The main dependencies that need to be addressed in `aidl_service.cpp` is:

1.  **Trusty-specific Binder extensions**: The service uses `RpcServerTrusty`, a
    Trusty-specific extension of the generic `RpcServer` from `libbinder`.
    Partners are expected to replace with their own implementation of
    `RpcServerTrusty`, while maintaining the existing method signatures,
    allowing to support connections from both remote clients (e.g. pVMs) or
    local clients (AuthMgrBE).

    TODO (b/474132122): in order to make aidl_service.cpp more portable, a RpcServerStorage class will be created for partners to re-implement. On Trusty, RpcServerStorage will be derived from RpcServerTrusty.

The other dependencies are expected to be reused:

1.  **Client Identification**: The service uses the `struct
    trusty_peer_id`: A generic container for a client's ID that supports
    unique identifiers of any length. Partners are expected to use this
    structure to publish their own client identification data.

2.  **Block Device**: See (block_device_tipc reuse
    guide)[../reused/block_device_tipc.md].
