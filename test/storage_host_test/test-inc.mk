# Copyright (C) 2021 The Android Open Source Project
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#      http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

# Build a version of the storage host test with particular flags
#
# args:
# HOST_TEST : Name of this test variant
# HOST_FLAGS : Build flags to set for this variant of the test

LOCAL_DIR := $(GET_LOCAL_DIR)
COMMON_DIR := $(LOCAL_DIR)/../common
STORAGE_DIR := $(LOCAL_DIR)/../..

include $(STORAGE_DIR)/common.mk

HOST_SRCS := \
	$(STORAGE_COMMON_SRCS) \
	$(STORAGE_COMMON_TIPC_SRCS) \
	$(STORAGE_DIR)/rpmb_dev/rpmb_dev.c \
	$(STORAGE_DIR)/rpmb.c \
	$(LOCAL_DIR)/library_shims.c \
	$(LOCAL_DIR)/storage_host_test.c \
	$(LOCAL_DIR)/storageproxy_shim.c \
	$(COMMON_DIR)/error_reporting_mock.c \

HOST_INCLUDE_DIRS += \
	$(COMMON_DIR) \
	$(LOCAL_DIR) \
	$(STORAGE_DIR) \
	$(STORAGE_DIR)/lib_internal/include \
	trusty/kernel/lib/libc-ext/include \
	trusty/user/base/interface/storage/include \

# block_device_tipc.h requires hwkey and system_state for declarations even
# though we aren't linking against it.
HOST_INCLUDE_DIRS += \
	trusty/user/base/interface/hwkey/include \
	trusty/user/base/interface/system_state/include \
	trusty/user/base/lib/hwkey/include \
	trusty/user/base/lib/system_state/include \
	trusty/user/base/lib/tipc/include \

# Turn on FULL_ASSERTs
HOST_FLAGS += -DBUILD_STORAGE_TEST=1

STORAGE_RPMB_PROTOCOL ?= MMC
HOST_FLAGS += \
	-DRPMB_PROTOCOL=RPMB_PROTOCOL_$(STORAGE_RPMB_PROTOCOL) \

HOST_FLAGS += -DSTORAGE_NS_RECOVERY_CLEAR_ALLOWED=1
HOST_FLAGS += -DSTORAGE_TDP_RECOVERY_CHECKPOINT_RESTORE_ALLOWED=1
HOST_FLAGS += -DHAS_FS_TDP=1
HOST_FLAGS += -DHAS_RPMB=1

# Set the API levels to the most recent version, so the test runs as if for a
# device about to ship.
HOST_FLAGS += -DTRUSTY_SHIPPING_API_LEVEL=202604
HOST_FLAGS += -DTRUSTY_API_LEVEL=202604

HOST_LIBS := \
	m \
	c++ \

HOST_DEPS := \
	trusty/user/base/host/boringssl \
	trusty/user/base/host/unittest \
	trusty/user/base/lib/hwkey/mock \
	trusty/user/base/lib/system_state/mock \

undefine STORAGE_COMMON_SRCS
undefine STORAGE_COMMON_TIPC_SRCS

include make/host_test.mk
