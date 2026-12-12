# SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
#
# SPDX-License-Identifier: LGPL-3.0-or-later
#
# Extra activation for the coverage environment of field_service. pixi sources a
# feature's scripts before the workspace's activate.sh, which reads
# FIELD_SERVICE_BUILD_DIR to use the instrumented build in build-coverage/.

export FIELD_SERVICE_BUILD_DIR=build-coverage
