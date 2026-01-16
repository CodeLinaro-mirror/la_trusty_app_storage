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

# go/keep-sorted start newline_separated=yes
# Controls whether Storage TA exposes the ISecureStorage AIDL interface.
STORAGE_AIDL_ENABLED ?= false

# Controls whether Storage TA sends error reports the Trusty metrics consumer.
STORAGE_ENABLE_ERROR_REPORTING ?= false

# Location of the library used to store superblock macs externally via a mac
# device, or empty if superblocks don't need external mac storage. Expected to
# be used when STORAGE_HAS_RPMB is false.
STORAGE_EXTERNAL_SUPER_BLOCK_MAC ?=

# If STORAGE_HAS_FS_NONSECURE_PERSIST is true, NSP uses a dedicated filesystem.
# Otherwise, it uses the same filesystem as TDP.
STORAGE_HAS_FS_NONSECURE_PERSIST ?= false

# If STORAGE_HAS_FS_TDP is true, TDP uses a dedicated filesystem. Otherwise, it
# uses the same filesystem as TP. Setting this requires that persist/0 points to
# a location in storageproxyd which is persistent.
STORAGE_HAS_FS_TDP ?= false

# If true, RPMB-backed filesystems are enabled and filesystems store superblocks
# on RPMB. If false, disable  RPMB-backed filesystems and store superblocks
# inline. False is expected to be used with STORAGE_EXTERNAL_SUPER_BLOCK_MAC.
STORAGE_HAS_RPMB ?= true

# Whether to allow Storage TA to fall back to an alternate file if the primary
# file can't be opened.
STORAGE_NS_ALTERNATE_SUPERBLOCK_ALLOWED ?= false

# Whether to allow Storage TA to recover from TD being corrupted during
# initialization by clearing TD.
STORAGE_NS_RECOVERY_CLEAR_ALLOWED ?= false

# Protocol to use to communicate with RMPB. Valid values: [MMC, UFS].
STORAGE_RPMB_PROTOCOL ?= MMC

# Controls behavior during userdata checkpointing. If false, attempting to
# commit changes to TD will fail, and committing changes to non-TD filesystems
# will succeed. This may cause unexpected data to be read from non-TD
# filesystems if the checkpoint is rolled back. (For example an app v2 could
# write data in v2 format, then the update rolls back and app v1 reads the v2
# data.) If true, committing changes to any filesystem will fail. Changes may
# instead be staged, and will cause them to be committed when checkpointing
# completes, or discarded if it's rolled back.
STORAGE_SUPPORT_STAGE_DURING_UDC ?= false

# Whether Storage TA should automatically create a checkpoint for TDP if system
# provisioning is no longer allowed and there's no existing TDP checkpoint.
STORAGE_TDP_AUTO_CHECKPOINT_ENABLED ?= false

# Whether to allow Storage TA to recover from TDP being corrupted during
# initialization by restoring TDP to its checkpointed state.
STORAGE_TDP_RECOVERY_CHECKPOINT_RESTORE_ALLOWED ?= false

# Makes TDP use a dedicated filesystem which is available as soon as Storage TA
# starts. Should only be set to true if STORAGE_HAS_FS_TDP is also true.
STORAGE_USE_EARLY_TDP ?= false

# WITH_HKDF_RPMB_KEY indicates that storage server derives rpmb key  from a
# random sequence stored in the rpmb partition itself, and that the storage
# server supports auto provisioning. Otherwise, keyslot will provide the rpmb
# key. By default we obtain rpmb key from keyslot.
WITH_HKDF_RPMB_KEY ?= false
# go/keep-sorted end

# Flags for debugging:
SS_DATA_DEBUG_IO ?= false

# Check flag compatibility
ifeq (false,$(call TOBOOL,$(STORAGE_HAS_RPMB)))
    ifeq ($(STORAGE_EXTERNAL_SUPER_BLOCK_MAC),)
        $(error STORAGE_HAS_RPMB is false so STORAGE_EXTERNAL_SUPER_BLOCK_MAC \
        should be set; superblock macs have to be stored somewhere.)
    endif
else
    ifneq ($(STORAGE_EXTERNAL_SUPER_BLOCK_MAC),)
        $(warning STORAGE_HAS_RPMB is true while \
        STORAGE_EXTERNAL_SUPER_BLOCK_MAC is set; superblocks will be stored in \
        RPMB and their macs will be redundantly kept in external storage.)
    endif
endif

ifeq (true,$(call TOBOOL,$(STORAGE_USE_EARLY_TDP)))
    ifeq (false,$(call TOBOOL,$(STORAGE_HAS_FS_TDP)))
        $(warning Overriding STORAGE_HAS_FS_TDP to be true since \
        STORAGE_USE_EARLY_TDP is true.)
    endif

    STORAGE_HAS_FS_TDP := true
endif
