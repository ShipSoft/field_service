<!--
SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration

SPDX-License-Identifier: LGPL-3.0-or-later
-->

# SHiP Field Service

[![Pixi Build](https://github.com/ShipSoft/field_service/actions/workflows/pixi-build.yml/badge.svg)](https://github.com/ShipSoft/field_service/actions/workflows/pixi-build.yml)
[![REUSE status](https://api.reuse.software/badge/github.com/ShipSoft/field_service)](https://api.reuse.software/info/github.com/ShipSoft/field_service)
[![codecov](https://codecov.io/gh/ShipSoft/field_service/graph/badge.svg)](https://codecov.io/gh/ShipSoft/field_service)

Framework-agnostic C++23 library exposing the SHiP magnetic field maps to
simulation (aegir) and reconstruction.

Maps are stored in the [SHiP field-map format](docs/field_map_format.md), a
versioned ROOT RNTuple layout. The library evaluates them with
[covfie](https://github.com/acts-project/covfie) (trilinear interpolation on a
regular grid).

The library has four parts:

- The core library (`SHiP::FieldService`) builds evaluators from in-memory maps. It
  depends on neither ROOT nor Geant4, so reconstruction can use it without
  pulling either in.
- The MapIO component (`SHiP::FieldServiceMapIO`, `BUILD_MAPIO`) reads and writes map
  files and needs ROOT.
- The G4Adapter component (`SHiP::FieldServiceG4Adapter`, `BUILD_G4_ADAPTER`) is
  a small Geant4 adapter, `G4MagFieldAdapter`.
- The ActsAdapter component (`SHiP::FieldServiceActsAdapter`,
  `BUILD_ACTS_ADAPTER`) is the ACTS counterpart, `ActsFieldAdapter`,
  an `Acts::MagneticFieldProvider`.

## Documentation

- User documentation is on the [Field Service page](https://shipsoft.github.io/Documentation/field_service/) of the SHiP software documentation.
- An [automatic class reference](https://shipsoft.github.io/field_service/) is built using Doxygen from comments in the C++ code.

## Layout

- `docs/field_map_format.md`: specification of the field-map file format.
- `docs/placements_format.md`: specification of the placement manifest, which
  says where each map sits in the geometry.
- `include/SHiP/FieldService/IFieldSource.h`: interface (point-query evaluator,
  list of named regions tagged by host-geometry volume name).
- `include/SHiP/FieldService/FieldMap.h`: in-memory map (grid, symmetry, values,
  provenance), `makeFieldEvaluator`, and the `translated` and `zeroOutside`
  wrappers that place a map and set its field outside the grid. Core, no ROOT.
- `include/SHiP/FieldService/FieldMapIO.h`: read and write map files, and
  `loadFieldRegions`, which loads the map of each magnet, and
  `readPlacements`, which reads the magnet list from a placement
  manifest. MapIO component.
- `include/SHiP/FieldService/G4MagFieldAdapter.h`: Geant4 adapter, built when
  `BUILD_G4_ADAPTER=ON`.
- `include/SHiP/FieldService/ActsFieldAdapter.h`: ACTS adapter, built when
  `BUILD_ACTS_ADAPTER=ON`.
- `tools/` (built with MapIO):
  - `fairship_to_fieldmap` converts FairShip's legacy ROOT field-map format;
    use `--symmetry quadrant_dipole` for quadrant-symmetric maps, and
    `--source` to record where the input came from.
  - `fieldmap_dump` prints map metadata, or evaluates a map at points read
    from stdin.
  - `generate_constant_fieldmap` writes a uniform map for closure tests.
  - `plot_field_map` plots a map as ROOT histograms and PDFs (B_y vs z plus
    xz/yz/xy planes).

## Install with pixi

The supported way to set up a build environment is [pixi](https://pixi.sh).
`pixi.toml` pins the toolchain and all required packages
(`mp-units`, `mdspan`, `geant4`, `acts-core`, `root`, `catch2`, `cmake`, `ninja`,
`cxx-compiler`).

```bash
git clone https://github.com/ShipSoft/field_service
cd field_service
pixi install
pixi run test
```

Available tasks: `configure`, `build`, `install`, `test`, `clean`.
`pixi run install` deploys the library, headers and CMake package files under
the pixi environment prefix so downstream consumers can `find_package`
`SHiPFieldService`.

The library looks for a map file where it is told to. `findFieldMapFile`
returns a path that exists as it is, and otherwise looks up the bare filename
of a relative path in the directories it is given. An absolute path is never
looked up elsewhere. `fieldMapDirectoriesFromEnvironment` returns
the directories installed maps live in, `$SHIPFIELD_ROOT/share/field` and then
`$CONDA_PREFIX/share/field`, and is the only function that reads the
environment. In a conda or pixi environment with `ship-field-maps` installed,
the maps are found without setting anything. The development activation
script sets `SHIPFIELD_ROOT` to the pixi environment prefix by default.

The SHiP muon shield and spectrometer maps, converted from FairShip, come in
the `ship-field-maps` package from
[ShipSoft/field_maps](https://github.com/ShipSoft/field_maps). It installs
them under `share/field/`, together with `placements.json` and
`field_maps.libsonnet`. Those two files give each map's position in the
geometry, which this format deliberately leaves out. To load them:

```cpp
auto const directories = SHiP::fieldMapDirectoriesFromEnvironment();
auto const manifest = SHiP::findFieldMapFile("placements.json", directories);
auto const placements = manifest.and_then(SHiP::readPlacements);
auto regions = placements.and_then([&](auto const& p) {
    return SHiP::loadFieldRegions(p.magnets, directories);
});
// Each step returns std::expected; regions.error() says what went wrong.
```

Magnets that use the same map of the same file share one evaluator within a
`loadFieldRegions` call. Nothing is cached between calls.

## Build directly with CMake

If you prefer to bring your own dependencies:

```bash
cmake -S . -B build
cmake --build build
ctest --test-dir build
```

The tests need an installed Catch2 3, which CMake locates with `find_package`.
If it is not under a default search path, add its install prefix to
`CMAKE_PREFIX_PATH`, either as a cache variable or as an environment variable.
Separate several prefixes with `;`.

```bash
cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/catch2
```

To configure without the tests, and so without Catch2, pass
`-DBUILD_TESTING=OFF`.

The optional components are on by default, and CMake looks for their
dependencies at configure time: the ActsAdapter needs Acts (Core), the
G4Adapter needs Geant4 and MapIO needs ROOT. Configuring fails if one of them is
missing. To build without Acts, turn the adapter off:

```bash
cmake -S . -B build -DBUILD_ACTS_ADAPTER=OFF
```

`-DBUILD_G4_ADAPTER=OFF` does the same for Geant4.

## Develop

Install the pre-commit hooks (covers `clang-format`, `gersemi`,
`reuse`, `codespell`, conventional-commit validation, and CITATION.cff
checks):

```bash
pixi run -e dev pre-commit install --hook-type pre-commit --hook-type commit-msg
```

See [`CONTRIBUTING.md`](CONTRIBUTING.md) for the full workflow.

## Use from aegir

Aegir consumes this via `find_package(SHiPFieldService REQUIRED COMPONENTS
G4Adapter MapIO)`. The aegir provider plugin `field_map_provider` constructs a
`SHiP::FieldMapSource` from jsonnet config and publishes it as a phlex Job
product; the aegir Geant4 module installs a per-magnet `G4FieldManager` on each
matching logical volume via the adapter.

## Use from Trout

Reconstruction has no volumes to attach regions to, so it places a single map
itself and hands ACTS one global field:

```cpp
auto const path = SHiP::findFieldMapFile(file, SHiP::fieldMapDirectoriesFromEnvironment());
auto const map = SHiP::readFieldMap(path.value().string(), name);
auto field = std::make_shared<SHiP::ActsFieldAdapter>(SHiP::translated(
    SHiP::zeroOutside(SHiP::makeFieldEvaluator(map), SHiP::extent(map)), translation));
```

with `find_package(SHiPFieldService REQUIRED COMPONENTS MapIO ActsAdapter)`.
