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

# This file exports the following common variables to be used in storage
# makefiles:
#	- STORAGE_COMMON_SRCS:      Core storage source files list
#	- STORAGE_COMMON_TIPC_SRCS: TIPC related storage source files list

STORAGE_SRC_DIR := $(GET_LOCAL_DIR)

# go/keep-sorted start skip_lines=1
STORAGE_COMMON_SRCS := \
	$(STORAGE_SRC_DIR)/block_allocator.c \
	$(STORAGE_SRC_DIR)/block_cache.c \
	$(STORAGE_SRC_DIR)/block_mac.c \
	$(STORAGE_SRC_DIR)/block_map.c \
	$(STORAGE_SRC_DIR)/block_set.c \
	$(STORAGE_SRC_DIR)/block_tree.c \
	$(STORAGE_SRC_DIR)/checkpoint.c \
	$(STORAGE_SRC_DIR)/crypt.c \
	$(STORAGE_SRC_DIR)/file.c \
	$(STORAGE_SRC_DIR)/super.c \
	$(STORAGE_SRC_DIR)/transaction.c \

# go/keep-sorted end

# go/keep-sorted start skip_lines=1
STORAGE_COMMON_TIPC_SRCS := \
	$(STORAGE_SRC_DIR)/block_device_tipc.c \
	$(STORAGE_SRC_DIR)/client.c \
	$(STORAGE_SRC_DIR)/rpmb_key.c \
	$(STORAGE_SRC_DIR)/tipc_service.c \

# go/keep-sorted end

undefine STORAGE_SRC_DIR
