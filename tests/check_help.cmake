# SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
#
# SPDX-License-Identifier: LGPL-3.0-or-later

# Run `${PROGRAM} --help` and check that it exits with status 0 and writes its
# usage to standard output. PASS_REGULAR_EXPRESSION cannot check either: it
# ignores the exit status and matches standard error as well.
#   cmake -DPROGRAM=<path> -P check_help.cmake
execute_process(
    COMMAND "${PROGRAM}" --help
    RESULT_VARIABLE result
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
)
if(NOT result STREQUAL "0")
    message(FATAL_ERROR "${PROGRAM} --help exited with ${result}\n${err}")
endif()
if(NOT out MATCHES "^Usage: ")
    message(
        FATAL_ERROR
        "${PROGRAM} --help did not start its standard output with 'Usage: '\n"
        "stdout:\n${out}\nstderr:\n${err}"
    )
endif()
