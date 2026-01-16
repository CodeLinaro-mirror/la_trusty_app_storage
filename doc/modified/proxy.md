# `proxy.c` Porting Guide

The `proxy.c` file is the main entry point for handling connections from the non-secure world `storageproxyd` daemon. It can be largely reused by partners.

## Legacy TIPC Service for Local Clients

The `proxy.c` file initializes the legacy TIPC service for local TEE clients via the `storage_tipc_service_init` function. As partners are only expected to support the AIDL interface for clients, this legacy service is not needed.

-   TODO(b/472319039): To enable partners to reuse `proxy.c` without modification, the legacy client port creation should be controlled by a build variable.


## Porting Guidance for Partners

Partners should comment out the call to `storage_tipc_service_init` in the `proxy_connect` function and the call to `storage_tipc_service_destroy` in `proxy_disconnect`. This will disable the legacy TIPC interface while keeping the main functionality of `proxy.c` intact.

### `proxy_connect` function

In `proxy_connect`, comment out the `storage_tipc_service_init` call and the corresponding error handling.

```c
//...
    session->magic = STORAGE_SESSION_MAGIC;
    session->service = &self->service;

    /*
     * The legacy TIPC service for local TEE clients is not required for partners.
     * Comment out the following lines to disable it.
     */
    // rc = storage_tipc_service_init(&session->tipc,
    //                               &session->service->block_device, hset);
    // if (rc < 0) {
    //    SS_ERR("%s: block_device_tipc_init failed (%d)\n", __func__, rc);
    //    goto err_init_block_device_tipc;
    // }

    session->proxy_ctx.ops.on_disconnect = proxy_disconnect;
    return &session->proxy_ctx;

// err_init_block_device_tipc:
//     free(session);
//...
```

### `proxy_disconnect` function

In `proxy_disconnect`, comment out the call to `storage_tipc_service_destroy`.

```c
//...
void proxy_disconnect(struct ipc_channel_context* ctx) {
    struct storage_session* session = proxy_context_to_session(ctx);
    struct storage_service* service = session->service;

    // storage_tipc_service_destroy(&session->tipc, &service->block_device);
    free(session);

    storage_service_disconnect(service);
}
//...
```
