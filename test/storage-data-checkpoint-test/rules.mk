# Copyright (C) 2025 The Android Open Source Project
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
#

LOCAL_DIR := $(GET_LOCAL_DIR)
STORAGE_DIR := $(LOCAL_DIR)/../..

MODULE := $(LOCAL_DIR)

MANIFEST := $(LOCAL_DIR)/manifest.json

MODULE_SRCS += \
	$(LOCAL_DIR)/main.cpp \

MODULE_LIBRARY_DEPS += \
	frameworks/native/libs/binder/trusty \
	trusty/user/base/interface/secure_storage/cpp \
	trusty/user/base/lib/libc-trusty \
	trusty/user/base/lib/libstdc++-trusty \
	trusty/user/base/lib/tipc \
	trusty/user/base/lib/storage \
	trusty/user/base/lib/unittest \

include $(STORAGE_DIR)/default_storage_flags.mk

ifeq (true,$(call TOBOOL,$(STORAGE_AIDL_ENABLED)))
MODULE_DEFINES += STORAGE_AIDL_ENABLED=1
endif

ifeq (true,$(call TOBOOL,$(STORAGE_SUPPORT_STAGE_DURING_UDC)))
MODULE_DEFINES += STORAGE_SUPPORT_STAGE_DURING_UDC=1
endif

include make/trusted_app.mk
