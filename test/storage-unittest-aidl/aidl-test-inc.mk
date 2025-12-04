# Copyright (C) 2024 The Android Open Source Project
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

LOCAL_DIR := $(GET_LOCAL_DIR)
STORAGE_DIR := $(LOCAL_DIR)/../..

MODULE_SRCS += \
	$(SRC_DIR)/lib.rs \

MODULE_LIBRARY_DEPS += \
	$(call FIND_CRATE,cfg-if) \
	$(call FIND_CRATE,libc) \
	$(call FIND_CRATE,log) \
	frameworks/native/libs/binder/trusty/rust \
	frameworks/native/libs/binder/trusty/rust/binder_rpc_server \
	frameworks/native/libs/binder/trusty/rust/rpcbinder \
	trusty/user/base/interface/secure_storage/rust \
	trusty/user/base/lib/trusty-std \
	trusty/user/base/lib/trusty-log \
	trusty/user/base/lib/tipc/rust \
	trusty/user/base/lib/service_manager/client \

MODULE_RUST_TESTS := true

include $(STORAGE_DIR)/default_storage_flags.mk

ifeq (true,$(call TOBOOL,$(STORAGE_HAS_RPMB)))
	MODULE_RUSTFLAGS += \
		--cfg 'feature="has_tp"' \

endif

ifeq (false,$(call TOBOOL,$(STORAGE_HAS_FS_TDP)))
	# With !HAS_FS_TDP, we fall back to using TDEA, which is available early.
	MODULE_RUSTFLAGS += \
		--cfg 'feature="early_tdp"' \

endif

ifeq (true,$(call TOBOOL,$(STORAGE_USE_EARLY_TDP)))
	MODULE_RUSTFLAGS += \
		--cfg 'feature="early_tdp"' \

endif

include make/library.mk
