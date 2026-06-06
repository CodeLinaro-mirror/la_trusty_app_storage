#!/bin/bash
#
# This script is used to wrap trusty_storage_tests_host.sh and pass the script
# as the test name to run. This script name shows up as the package name in the
# presubmit and postsubmit test results. This is not required for the tests to
# pass, but it makes it easier to find the test results for each run.
#
# Remove the trusty_storage_tests_host_ prefix from the script name to get the
# test name argument passed to trusty_storage_tests_host.sh.

SCRIPT_DIR=$(realpath $(dirname ${BASH_SOURCE}))
SCRIPT_NAME=$(basename ${BASH_SOURCE})
TEST_NAME=${SCRIPT_NAME#trusty_storage_tests_host_}
EXTRA_ARGS=""
if [[ "${TEST_NAME}" == "super_block_mac."* ]]; then
    TEST_NAME=${TEST_NAME#super_block_mac.}
    EXTRA_ARGS=-m
fi
${SCRIPT_DIR}/trusty_storage_tests_host.sh ${EXTRA_ARGS} -s ${TEST_NAME}