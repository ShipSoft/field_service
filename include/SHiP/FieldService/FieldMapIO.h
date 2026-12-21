// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once

// Reader and writer for the SHiP field-map format (docs/field_map_format.md),
// a ROOT RNTuple named "field_maps" with one entry per map. Part of the MapIO
// component (SHiP::FieldServiceMapIO), which depends on ROOT; the core
// library does not.

#include "SHiP/FieldService/FieldMap.h"
#include "SHiP/FieldService/IFieldSource.h"

#include <array>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace SHiP {

/// Format version written by this library. Readers accept any minor version
/// of a major version they know.
inline constexpr std::uint16_t kFieldMapFormatMajor = 1;
inline constexpr std::uint16_t kFieldMapFormatMinor = 0;

/// Name of the RNTuple holding the maps.
inline constexpr char const* kFieldMapNTupleName = "field_maps";

struct FieldMapWriteOptions {
    /// Store field values with only this many bits (10 to 31) of each float,
    /// dropping low mantissa bits, to shrink the file. 0 keeps full float32.
    /// Readers always get float, whatever the setting.
    unsigned truncated_bits = 0;
};

/// Read every map in `path`. Throws `std::runtime_error` if the file is not a
/// field-map file, uses an unknown major version, or holds a malformed map.
[[nodiscard]] std::vector<FieldMap> readFieldMaps(std::string const& path);

/// Read the map called `name` from `path`; throws if there is none.
[[nodiscard]] FieldMap readFieldMap(std::string const& path, std::string const& name);

/// Write `maps` to a new file at `path`, replacing any existing file. Each map
/// is validated and names must be unique. Empty `provenance.producer` and
/// `provenance.created_utc` are filled in with this library and the current
/// time.
void writeFieldMaps(std::string const& path, std::span<FieldMap const> maps,
                    FieldMapWriteOptions const& options = {});

/// Where one magnet's field comes from and where it sits.
struct FieldMapMagnet {
    std::string name;
    std::string volume_pattern;
    std::string file;
    std::string map;
    /// Global position of the map's local origin. Maps are stored in
    /// their own frame; the global field at p is the map's field at
    /// p - translation.
    Vec3<Length> translation{};
};

/// Read the maps of `magnets` and build one field region per magnet, in the
/// same order.
///
/// Each magnet's `file` is located with `findFieldMapFile(file, directories)`.
/// Magnets that name the same map of the same file share one evaluator, so
/// its values are held in memory once. Nothing is kept between calls.
///
/// The error names the magnet whose map could not be located or read.
[[nodiscard]] std::expected<std::vector<FieldRegion>, std::string> loadFieldRegions(
    std::span<FieldMapMagnet const> magnets, std::span<std::filesystem::path const> directories);

/// `IFieldSource` holding a fixed set of regions, for example from
/// `loadFieldRegions`.
class FieldMapSource final : public IFieldSource {
   public:
    explicit FieldMapSource(std::vector<FieldRegion> regions) : regions_{std::move(regions)} {}

    [[nodiscard]] std::vector<FieldRegion> const& regions() const override { return regions_; }

   private:
    std::vector<FieldRegion> regions_;
};

/// Placement manifest version this library reads (docs/placements_format.md).
inline constexpr int kPlacementsFormatVersion = 1;

/// Contents of a placement manifest: where each magnet's map sits, and the
/// geometry version those positions were taken from.
struct FieldMapPlacements {
    std::string geometry_package;
    std::string geometry_version;
    /// One entry per magnet, in manifest order. `file` is absolute: map files
    /// are looked up next to the manifest.
    std::vector<FieldMapMagnet> magnets;
};

/// Read the placement manifest in the file `manifest`. The path is used as
/// given; locate an installed manifest with `findFieldMapFile` first.
///
/// The error says what is wrong if the file cannot be opened, is not valid
/// JSON, has an unknown `format_version`, or a magnet entry is malformed or
/// refers to a map the manifest does not list.
[[nodiscard]] std::expected<FieldMapPlacements, std::string> readPlacements(
    std::filesystem::path const& manifest);

}  // namespace SHiP
