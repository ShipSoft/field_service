# SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
#
# SPDX-License-Identifier: LGPL-3.0-or-later
#
# Pixi activation script for field_service.
# Sourced automatically by `pixi run` / `pixi shell`.

export SHIPFIELD_ROOT="${SHIPFIELD_ROOT:-$CONDA_PREFIX}"

# Build tree to take the libraries from. The coverage environment sets it to
# build-coverage/ (activate-coverage.sh) so the instrumented build does not
# replace the normal one.
export FIELD_SERVICE_BUILD_DIR="${FIELD_SERVICE_BUILD_DIR:-build}"

# Allow running the freshly-built shared library before `pixi run install`.
export LD_LIBRARY_PATH="$PIXI_PROJECT_ROOT/$FIELD_SERVICE_BUILD_DIR${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
