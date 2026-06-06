#!/bin/bash

set -e
set -o pipefail

SCRIPT_DIR=$(realpath $(dirname ${BASH_SOURCE}))

KEEP_SERVERS=false
RUN_DIR=""
ALL_TESTS_PASSED=false
SINGLE_TEST=""
GTEST_DISABLE_PREFIX=""
GTEST_OUTPUT_ACTIVE=false
TEST_NAME_PREFIX=""
USE_SUPER_BLOCK_MAC=""

while getopts "d:ks:-:m" opt; do
    case ${opt} in
        d )
            RUN_DIR=$OPTARG
            ;;
        k )
            KEEP_SERVERS=true
            ;;
        s )
            SINGLE_TEST=$OPTARG
            ;;
        m )
            USE_SUPER_BLOCK_MAC=_super_block_mac
            ;;
        - )
            case "${OPTARG}" in
                # atest passes this long option unconditionally when running
                # the tests as a gtest.
                # Ignore it and continue.
                gtest_print_time )
                    ;;
                * )
                    echo "Unknown long option: $OPTARG"
                    exit 1
                    ;;
            esac
            ;;
        \? )
            echo "Usage: $0 [-d <dir>] [-k] [-s <test>] [-m]"
            echo "  -d <dir>  : Directory to use for the tests."
            echo "  -k        : Keep servers running after the tests."
            echo "  -s <test> : Run a single test or test sequence."
            echo "  -m        : Use super block mac device configuration. When using -d or -k,"
            echo "              use the same -m option for all invocations."
            exit 1
            ;;
    esac
done

# Start a server and save its pid to a file.
# $1: server name
# $2: server command
# $3: socket file name (optional)
function start_server {
    if [ -f $1.pid ]; then
        if ps -p $(cat $1.pid) > /dev/null; then
            echo $1 server already started and is still running
            return
        else
            echo $1 pid file exists but server is not running
            rm $1.pid
        fi
    fi
    if [ $# -ge 3 ] && [ -S $3 ]; then
        echo $1 server socket, $3, already exists, remove it.
        rm $3
    fi
    echo Starting $1 server
    $2 &> >(sed --unbuffered -e "s/^/$1 server: /" -e '$a\') &
    echo $! > $1.pid
    echo $1 server started
}

function stop_server {
    echo Stopping $1 server
    if /usr/sbin/start-stop-daemon --stop --pidfile $1.pid --remove-pidfile --retry 10; then
        echo $1 server stopped
    else
        echo "$1 server not stopped (status $?)"
    fi
}

function start_rpmb_dev {
    if [ ! -f RPMS_DATA ]; then
        ${SCRIPT_DIR}/rpmb_dev.host -d RPMS_DATA --init --size 2048
    fi
    start_server rpmb_dev "${SCRIPT_DIR}/rpmb_dev.host -d RPMS_DATA --sock rpmb_sock --verbose" rpmb_sock

    # Wait for the rpmb_dev server to create the socket since storageproxyd will
    # fail if the socket does not exist.
    while [ ! -S rpmb_sock ]; do
        echo Waiting for rpmb_dev server to create the socket
        sleep 0.1
    done
}

function start_storage_server {
    start_server storage "${SCRIPT_DIR}/trusty_user_app_storage_server_host${USE_SUPER_BLOCK_MAC}${TRUSTY_API_LEVELS}"
}

function start_storageproxy {
    mkdir -p ns_fs_data_ss
    mkdir -p ns_fs_persist_ss
    if [ ! -e ns_fs_data_ss/persist ]; then
        ln -sr ns_fs_persist_ss ns_fs_data_ss/persist
    fi
    local STORAGEPROXY_CMD=(
        "${SCRIPT_DIR}/storageproxyd_host"
        "--trusty_dev UDS:"
        "--data_path ns_fs_data_ss"
        "--rpmb_dev rpmb_sock"
        "--dev_type sock"
    )
    start_server storageproxy "${STORAGEPROXY_CMD[*]}"
}

function start_all_servers {
    start_rpmb_dev
    start_storage_server
    start_storageproxy
}

function stop_all_servers {
    stop_server storageproxy
    stop_server storage
    stop_server rpmb_dev
}

function storage_test_reboot {
    stop_all_servers
    start_all_servers
}

function storage_test_factory_reset {
    stop_all_servers
    rm -r ns_fs_data_ss
    start_all_servers
}

function on_exit {
    if [ "$KEEP_SERVERS" = "false" ]; then
        stop_all_servers
        if [ "$CLEANUP_DIR" = "true" ]; then
            echo Remove ${TMP_DIR}
            rm -r ${TMP_DIR}
        fi
    elif [ "$CLEANUP_DIR" = "true" ]; then
        echo Servers are still running in ${TMP_DIR}.
    fi

    # Print a test status message after all shutdown and cleanup logs.
    if [ "$ALL_TESTS_PASSED" = "true" ]; then
        echo All tests passed
    else
        if [ "${GTEST_OUTPUT_ACTIVE}" == "script" ]; then
            TIME_END=$(date +%s%3N)
            echo "[  FAILED  ] ${TEST_SEQUENCE_NAME}.${TEST_NAME_PREFIX#${TEST_SEQUENCE_NAME}/} ($((TIME_END - TIME_START)) ms)"
            local SKIPPED=0
            while ((TEST_SEQUENCE_STEP_STARTED_COUNT < TEST_SEQUENCE_EXPECTED_COUNT)); do
                ((++TEST_SEQUENCE_STEP_STARTED_COUNT))
                echo "[  SKIPPED ] ${TEST_SEQUENCE_NAME}.${TEST_SEQUENCE_STEP_STARTED_COUNT}"
                ((++SKIPPED))
            done
            echo "[==========] ${TEST_SEQUENCE_STEP_STARTED_COUNT} tests ran ($((TIME_END - TEST_SEQUENCE_TIME_START)) ms total)."
            echo "[  PASSED  ] ${TEST_SEQUENCE_STEP_FINISHED_COUNT} tests."
            echo "[  FAILED  ] $((TEST_SEQUENCE_STEP_STARTED_COUNT - TEST_SEQUENCE_STEP_FINISHED_COUNT - SKIPPED)) tests."
            echo "[  SKIPPED ] ${SKIPPED} tests."
        fi
        if [ "${GTEST_OUTPUT_ACTIVE}" == "false" ]; then
            # If atest has already seen a successful gtest run, then it ignores
            # the exit status of this script. Show a fake test result to
            # indicate that the overall test sequence failed.
            echo One or more nested tests failed
            echo "[==========] Running 1 tests from ${TEST_NAME_PREFIX}SCRIPT test suite"
            echo "[ RUN      ] ${TEST_NAME_PREFIX}SCRIPT.FAILURE"
            echo "Test sequence failed outside of the unfiltered gtest run."
            echo "[  FAILED  ] ${TEST_NAME_PREFIX}SCRIPT.FAILURE (0 ms)"
            echo "[==========] 1 tests ran (0 ms total)."
            echo "[  FAILED  ] 1 tests."
        fi
        echo One or more tests failed
    fi
}

function storage_unittest {
    local TEST_NAME_PREFIX="${USE_SUPER_BLOCK_MAC:+super_block_mac/}${TEST_NAME_PREFIX}"
    echo Start storage_unittest${TRUSTY_API_LEVELS} $* TEST_NAME_PREFIX=${TEST_NAME_PREFIX} GTEST_DISABLE_PREFIX=${GTEST_DISABLE_PREFIX}
    # storage_unittest prints the same test suite name and test name when run
    # on tp, tdp etc. atest wants all the test names to be unique. Add a name
    # prefix (from TEST_NAME_PREFIX) to each test suite to satisfy this
    # requirement and also make the test output easier to understand.
    #
    # While atest accepts multiple gtest runs in a single invocation, the
    # current presubmit builds do not support this. For tests that need to run
    # storage_unittest multiple times, e.g. to simulate a reboot,
    # GTEST_DISABLE_PREFIX is used to disable all but one storage_unittest run.
    if [ -z "${GTEST_DISABLE_PREFIX}" ]; then
        GTEST_OUTPUT_ACTIVE=raw
    else
        GTEST_OUTPUT_ACTIVE=script
        ((++TEST_SEQUENCE_STEP_STARTED_COUNT))
        echo "[ RUN      ] ${TEST_SEQUENCE_NAME}.${TEST_NAME_PREFIX#${TEST_SEQUENCE_NAME}/}"
    fi
    TIME_START=$(date +%s%3N)
    ${SCRIPT_DIR}/trusty_user_app_storage_test_storage_unittest${TRUSTY_API_LEVELS} $* 2>&1 |
        sed --unbuffered \
            -e "s/\(\[.\{10\}\] \)\([^ ]*\.[^ ]*\)/\1${TEST_NAME_PREFIX//\//\\\/}\2/" \
            -e "s/\[\(.\{10\}\)\]/\[${GTEST_DISABLE_PREFIX//\//\\\/}\1\]/"
    TIME_END=$(date +%s%3N)
    if [ -n "${GTEST_DISABLE_PREFIX}" ]; then
        echo "[       OK ] ${TEST_SEQUENCE_NAME}.${TEST_NAME_PREFIX#${TEST_SEQUENCE_NAME}/} ($((TIME_END - TIME_START)) ms)"
        ((++TEST_SEQUENCE_STEP_FINISHED_COUNT))
    fi
    GTEST_OUTPUT_ACTIVE=false
}

# Start a test sequence with the name in $1 and number of steps in $2.
function start_test_sequence {
    # Disable test output from the nested gtest runs.
    GTEST_DISABLE_PREFIX="NESTED:"
    TEST_SEQUENCE_NAME=$1
    TEST_SEQUENCE_EXPECTED_COUNT=$2
    TEST_SEQUENCE_STEP_STARTED_COUNT=0
    TEST_SEQUENCE_STEP_FINISHED_COUNT=0
    echo "[==========] Running $2 tests from $1 test suite"
    TEST_SEQUENCE_TIME_START=$(date +%s%3N)
}

# Finish a test sequence with the name in $1 and number of steps in $2.
function finish_test_sequence {
    TEST_SEQUENCE_TIME_END=$(date +%s%3N)
    echo "[==========] $2 tests ran ($((TEST_SEQUENCE_TIME_END - TEST_SEQUENCE_TIME_START)) ms total)."
    echo "[  PASSED  ] $2 tests."
    GTEST_DISABLE_PREFIX=""
}

# Run the main test suites for the given filesystem (tp, tdea, tdp, td, nsp
# without an additional suffix). Pass the filesystem to check in $1.
function test_sequence_ {
    echo "Running main test: $1"
    TEST_NAME_PREFIX="$1/"
    storage_unittest com.android.storage-unittest.$1
}

# Run a test sequence to check that files persist across reboots and factory
# resets as expected. Pass the filesystem to check in $1. If the filesystem
# should persist across factory resets, pass "check" in $2. Otherwise, pass
# "isclean" in $2.
function test_sequence_init-check-clean. {
    echo "Running init-check-clean test: $1 (after factory reset: $2)"
    start_test_sequence init-check-clean/$1 6

    TEST_NAME_PREFIX="init-check-clean/$1/1-setup/"
    storage_unittest com.android.storage-unittest.$1.init

    storage_test_reboot
    TEST_NAME_PREFIX="init-check-clean/$1/2-after-reboot/"
    storage_unittest com.android.storage-unittest.$1.check

    storage_test_factory_reset
    TEST_NAME_PREFIX="init-check-clean/$1/3-after-factory-reset/"
    storage_unittest com.android.storage-unittest.$1.$2

    storage_test_reboot
    TEST_NAME_PREFIX="init-check-clean/$1/4-after-factory-reset-and-reboot/"
    storage_unittest com.android.storage-unittest.$1.$2

    TEST_NAME_PREFIX="init-check-clean/$1/5-cleanup/"
    storage_unittest com.android.storage-unittest.$1.clean
    TEST_NAME_PREFIX="init-check-clean/$1/6-check-cleanup/"
    storage_unittest com.android.storage-unittest.$1.isclean

    finish_test_sequence init-check-clean/$1 6
}

function test_sequence_api_level_compatibility_upgrade. {
    echo "Running test_sequence_api_level_compatibility_upgrade"
    start_test_sequence api_level_compatibility_upgrade/$1 3

    TRUSTY_API_LEVELS=_202504
    storage_test_reboot
    TEST_NAME_PREFIX="api_level_compatibility_upgrade/$1/1-setup-at-202504/"
    storage_unittest com.android.storage-unittest.$1.init

    TRUSTY_API_LEVELS=_202504_202604
    storage_test_reboot
    TEST_NAME_PREFIX="api_level_compatibility_upgrade/$1/2-after-reboot-to-202504_202604/"
    storage_unittest com.android.storage-unittest.$1.check

    TEST_NAME_PREFIX="api_level_compatibility_upgrade/$1/3-cleanup/"
    storage_unittest com.android.storage-unittest.$1.clean

    finish_test_sequence api_level_compatibility_upgrade/$1 3
}

function test_sequence_api_level_compatibility_downgrade. {
    echo "Running test_sequence_api_level_compatibility_downgrade"
    start_test_sequence api_level_compatibility_downgrade/$1 6

    TRUSTY_API_LEVELS=_202504_202604
    storage_test_reboot
    TEST_NAME_PREFIX="api_level_compatibility_downgrade/$1/1-setup-at-202504_202604/"
    storage_unittest com.android.storage-unittest.$1.init

    TRUSTY_API_LEVELS=_202504
    storage_test_reboot
    TEST_NAME_PREFIX="api_level_compatibility_downgrade/$1/2-after-reboot-to-202504/"
    storage_unittest com.android.storage-unittest.$1.check

    # Clean persistent files visible at the 202504 api level
    TEST_NAME_PREFIX="api_level_compatibility_downgrade/$1/3-clean-at-202504/"
    storage_unittest com.android.storage-unittest.$1.clean

    TEST_NAME_PREFIX="api_level_compatibility_downgrade/$1/4-full-test-after-clean-at-202504_202604/"
    storage_unittest com.android.storage-unittest.$1

    TRUSTY_API_LEVELS=
    storage_test_reboot

    # Clean persistent files that were not visible at the 202504 api level
    TEST_NAME_PREFIX="api_level_compatibility_downgrade/$1/5-reclean-at-202604/"
    storage_unittest com.android.storage-unittest.$1.clean

    TEST_NAME_PREFIX="api_level_compatibility_downgrade/$1/6-full-test-after-reclean-at-202604/"
    storage_unittest com.android.storage-unittest.$1

    finish_test_sequence api_level_compatibility_downgrade/$1 6
}

TEST_RUN_COUNT=0
# Run a command with arguments, $*, if ${SINGLE_TEST} is not set or if it
# matches the second argument.
function run_cond {
    MATCH_TEST="${1#test_sequence_}$2"

    # SUPER_BLOCK_MAC does not support tp.
    if [[ -n "${USE_SUPER_BLOCK_MAC}" && "$2" == "tp" ]]; then
        return
    fi
    if [ "${SINGLE_TEST:-${MATCH_TEST}}" == "${MATCH_TEST}" ]; then
        let ++TEST_RUN_COUNT
        $*
    fi
}

# Select the directory storage all the state for the tests. If RUN_DIR is
# set (with the -d <dir> script argument) use the directory specified by
# RUN_DIR. Otherwise, create a temporary directory.
if [ -n "$RUN_DIR" ]; then
    TMP_DIR=$(realpath $RUN_DIR)
    mkdir -p ${TMP_DIR}
    CLEANUP_DIR=false
else
    TMP_DIR=$(mktemp -d --tmpdir tmp.trusty_storage_tests_host.XXXXXXXXXX)
    CLEANUP_DIR=true
fi

echo use dir ${TMP_DIR}
trap on_exit EXIT

cd ${TMP_DIR}

# Clear the api levels suffix to use the latest/default API level binaries.
TRUSTY_API_LEVELS=
start_all_servers

run_cond test_sequence_ tp
run_cond test_sequence_ tdea
run_cond test_sequence_ tdp
run_cond test_sequence_ td
run_cond test_sequence_ nsp

run_cond test_sequence_init-check-clean. tp check
run_cond test_sequence_init-check-clean. tdea check
run_cond test_sequence_init-check-clean. tdp check
run_cond test_sequence_init-check-clean. td isclean
run_cond test_sequence_init-check-clean. nsp check

run_cond test_sequence_api_level_compatibility_upgrade. tp
run_cond test_sequence_api_level_compatibility_upgrade. tdp
run_cond test_sequence_api_level_compatibility_upgrade. td

run_cond test_sequence_api_level_compatibility_downgrade. tp
run_cond test_sequence_api_level_compatibility_downgrade. tdp
run_cond test_sequence_api_level_compatibility_downgrade. td

if [ "$TEST_RUN_COUNT" = "0" ]; then
    echo "Unknown test: $SINGLE_TEST"
    exit 1
fi

ALL_TESTS_PASSED=true
