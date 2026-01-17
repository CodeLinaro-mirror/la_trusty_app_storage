# Copyright (C) 2026 The Android Open Source Project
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

# Test with staging support enabled
HOST_TEST := storage_host_test
HOST_FLAGS := -DSTORAGE_SUPPORT_STAGE_DURING_UDC=1
include trusty/user/app/storage/test/storage_host_test/test-inc.mk

# Don't set STORAGE_SUPPORT_STAGE_DURING_UDC, so staging will be unsupported
HOST_TEST := storage_host_test_no_staging
HOST_FLAGS :=
include trusty/user/app/storage/test/storage_host_test/test-inc.mk
