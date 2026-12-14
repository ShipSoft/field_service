# SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
#
# SPDX-License-Identifier: LGPL-3.0-or-later
#
# Pixi activation script for field_service.
# Sourced automatically by `pixi run` / `pixi shell`.

export SHIPFIELD_ROOT="${SHIPFIELD_ROOT:-$CONDA_PREFIX}"

# Build tree to take the libraries from: the instrumented build-coverage/ in
# the coverage environment, build/ in all others. Set from the environment
# name, not inherited, so a `pixi run` from inside a coverage shell does not
# pick up build-coverage/.
if [ "${PIXI_ENVIRONMENT_NAME:-}" = coverage ]; then
    export FIELD_SERVICE_BUILD_DIR=build-coverage
else
    export FIELD_SERVICE_BUILD_DIR=build
fi

# Allow running the freshly-built shared library before `pixi run install`.
export LD_LIBRARY_PATH="$PIXI_PROJECT_ROOT/$FIELD_SERVICE_BUILD_DIR${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
