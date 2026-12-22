// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "SHiP/FieldService/FieldMap.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <format>
#include <initializer_list>
#include <limits>
#include <memory>
#include <mp-units/math.h>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace SHiP {

namespace {

/// Canonical path of `candidate`, or nothing if there is no such file. The
/// error says why the file could not be examined.
std::expected<std::optional<std::filesystem::path>, std::string> canonicalIfExists(
    std::filesystem::path const& candidate) {
    std::error_code ec;
    if (std::filesystem::exists(candidate, ec)) {
        if (auto canonical = std::filesystem::canonical(candidate, ec); !ec) {
            return canonical;
        }
    }
    if (ec) {
        return std::unexpected{"cannot examine '" + candidate.string() + "': " + ec.message()};
    }
    return std::nullopt;
}

}  // namespace

std::expected<std::filesystem::path, std::string> findFieldMapFile(
    std::filesystem::path const& path, std::span<std::filesystem::path const> directories) {
    auto const as_given = canonicalIfExists(path);
    if (!as_given) {
        return std::unexpected{as_given.error()};
    }
    if (*as_given) {
        return **as_given;
    }

    auto message = "cannot locate field map '" + path.string() + "'";
    if (path.is_absolute()) {
        return std::unexpected{std::move(message)};
    }

    auto const bare = path.filename();
    for (auto const& directory : directories) {
        auto const found = canonicalIfExists(directory / bare);
        if (!found) {
            return std::unexpected{found.error()};
        }
        if (*found) {
            return **found;
        }
    }

    if (directories.empty()) {
        message += "; no directories were given to search for '" + bare.string() + "'";
    } else {
        message += "; looked for '" + bare.string() + "' in";
        for (auto const& directory : directories) {
            message += " '" + directory.string() + "'";
        }
    }
    return std::unexpected{std::move(message)};
}

std::vector<std::filesystem::path> fieldMapDirectoriesFromEnvironment() {
    // amaru-boundary: installed maps are found through SHIPFIELD_ROOT, which
    // the development activation script sets, or else through the conda
    // environment the packages are installed in. Nothing else in the library
    // reads the environment. An empty value counts as unset: it would make
    // the lookup relative to the working directory.
    std::vector<std::filesystem::path> directories;
    for (auto const* variable : {"SHIPFIELD_ROOT", "CONDA_PREFIX"}) {
        // NOLINTNEXTLINE(concurrency-mt-unsafe): read once, where a job is configured
        auto const* root = std::getenv(variable);
        if (root == nullptr || *root == '\0') {
            continue;
        }
        auto directory = std::filesystem::path(root) / "share" / "field";
        if (std::ranges::find(directories, directory) == directories.end()) {
            directories.push_back(std::move(directory));
        }
    }
    return directories;
}

// Unlike findFieldMapFile, this also looks up the filename of an absolute path.
std::string resolveFieldMapPath(std::string const& path) {
    if (std::filesystem::exists(path)) {
        return std::filesystem::canonical(path).string();
    }
    auto const bare = std::filesystem::path(path).filename();
    for (auto const& directory : fieldMapDirectoriesFromEnvironment()) {
        auto const resolved = directory / bare;
        if (std::filesystem::exists(resolved)) {
            return std::filesystem::canonical(resolved).string();
        }
    }
    throw std::runtime_error("Cannot locate field map '" + path +
                             "'; set SHIPFIELD_ROOT, install the maps in the active conda "
                             "environment or provide an absolute path");
}

std::size_t FieldMapGrid::size() const {
    return static_cast<std::size_t>(n[0]) * n[1] * n[2];
}

namespace {

template <typename View, typename Values>
View view_of(FieldMapGrid const& grid, Values& values) {
    if (values.size() != grid.size()) {
        throw std::invalid_argument(std::format("FieldMapGrid::view: {} values for a grid of {}",
                                                values.size(), grid.size()));
    }
    return View{values.data(), grid.n[0], grid.n[1], grid.n[2]};
}

}  // namespace

FieldMapView FieldMapGrid::view(std::vector<float>& values) const {
    return view_of<FieldMapView>(*this, values);
}

ConstFieldMapView FieldMapGrid::view(std::vector<float> const& values) const {
    return view_of<ConstFieldMapView>(*this, values);
}

Length FieldMapGrid::node(std::size_t axis, std::size_t i) const {
    return min[axis] +
           static_cast<double>(i) * (max[axis] - min[axis]) / static_cast<double>(n[axis] - 1);
}

FieldMapSymmetry FieldMapSymmetry::quadrantDipole() {
    using enum Parity;
    FieldMapSymmetry s;
    s.mirror = {true, true, false};
    s.parity = {Row{odd, even, even}, Row{odd, even, odd}, kEven};
    return s;
}

namespace {

/// Check each axis of `map`'s grid; the total node count if they are fine.
std::expected<std::size_t, std::string> checkAxes(FieldMap const& map) {
    auto const& g = map.grid;
    std::size_t total = 1;
    for (auto const [axis, lo, hi, n, mirrored] :
         std::views::zip(std::string_view{"xyz"}, g.min, g.max, g.n, map.symmetry.mirror)) {
        if (n < 2) {
            return std::unexpected{std::format("axis {} needs at least 2 nodes", axis)};
        }
        if (!isfinite(lo) || !isfinite(hi) || !(hi > lo)) {
            return std::unexpected{std::format("axis {} needs finite bounds with max > min", axis)};
        }
        if (mirrored && lo != Length::zero()) {
            return std::unexpected{std::format("mirrored axis {} must start at 0", axis)};
        }
        if (total > std::numeric_limits<std::size_t>::max() / n) {
            return std::unexpected{"node count overflows"};
        }
        total *= n;
    }
    return total;
}

std::expected<void, std::string> checkParity(FieldMap const& map) {
    // Parity has a fixed underlying type, so any int8 value casts to it.
    for (auto const p : map.symmetry.parity | std::views::join) {
        if (p != Parity::odd && p != Parity::even) {
            return std::unexpected{"parity entries must be odd or even"};
        }
    }
    return {};
}

std::expected<void, std::string> checkFinite(char component, std::vector<float> const& values) {
    for (auto const [i, v] : std::views::enumerate(values)) {
        if (!std::isfinite(v)) {
            return std::unexpected{std::format("B{}[{}] is not finite", component, i)};
        }
    }
    return {};
}

/// Check that each component has `total` finite values.
std::expected<void, std::string> checkValues(FieldMap const& map, std::size_t total) {
    if (map.bx.size() != total || map.by.size() != total || map.bz.size() != total) {
        return std::unexpected{std::format("expected {} values per component, got {}/{}/{}", total,
                                           map.bx.size(), map.by.size(), map.bz.size())};
    }
    return checkFinite('x', map.bx)
        .and_then([&map] { return checkFinite('y', map.by); })
        .and_then([&map] { return checkFinite('z', map.bz); });
}

}  // namespace

std::expected<void, std::string> checkFieldMap(FieldMap const& map) {
    auto const named = [&map](std::string const& what) {
        return "field map '" + map.name + "': " + what;
    };
    if (map.name.empty()) {
        return std::unexpected{named("name must not be empty")};
    }
    return checkAxes(map)
        .and_then([&map](std::size_t total) {
            return checkParity(map).transform([total] { return total; });
        })
        .and_then([&map](std::size_t total) { return checkValues(map, total); })
        .transform_error(named);
}

void validate(FieldMap const& map) {
    if (auto const ok = checkFieldMap(map); !ok) {
        throw std::invalid_argument(ok.error());
    }
}

bool FieldBox::contains(Length x, Length y, Length z) const {
    // Written so that NaN compares false.
    return x >= min[0] && x <= max[0] && y >= min[1] && y <= max[1] && z >= min[2] && z <= max[2];
}

FieldBox extent(FieldMap const& map) {
    FieldBox box{.min = map.grid.min, .max = map.grid.max};
    for (std::size_t a = 0; a < 3; ++a) {
        if (map.symmetry.mirror.at(a)) {
            box.min.at(a) = -box.max.at(a);
        }
    }
    return box;
}

namespace {

class TranslatedEvaluator final : public IFieldEvaluator {
   public:
    TranslatedEvaluator(std::shared_ptr<IFieldEvaluator> inner, Vec3<Length> const& offset)
        : inner_{std::move(inner)}, offset_{offset} {}

    [[nodiscard]] std::array<field_q, 3> at(pos_q x, pos_q y, pos_q z) const override {
        return inner_->at(x - offset_[0], y - offset_[1], z - offset_[2]);
    }

   private:
    std::shared_ptr<IFieldEvaluator> inner_;
    Vec3<Length> offset_;
};

class ZeroOutsideEvaluator final : public IFieldEvaluator {
   public:
    ZeroOutsideEvaluator(std::shared_ptr<IFieldEvaluator> inner, FieldBox const& box)
        : inner_{std::move(inner)}, box_{box} {}

    [[nodiscard]] std::array<field_q, 3> at(pos_q x, pos_q y, pos_q z) const override {
        using mp_units::si::tesla;
        if (box_.contains(x, y, z)) {
            return inner_->at(x, y, z);
        }
        return {0.0 * tesla, 0.0 * tesla, 0.0 * tesla};
    }

   private:
    std::shared_ptr<IFieldEvaluator> inner_;
    FieldBox box_;
};

}  // namespace

std::shared_ptr<IFieldEvaluator> translated(std::shared_ptr<IFieldEvaluator> inner,
                                            Vec3<Length> const& offset) {
    if (!inner) {
        throw std::invalid_argument("translated: null evaluator");
    }
    for (auto const v : offset) {
        if (!isfinite(v)) {
            throw std::invalid_argument("translated: offset must be finite");
        }
    }
    if (offset == Vec3<Length>{}) {
        return inner;
    }
    return std::make_shared<TranslatedEvaluator>(std::move(inner), offset);
}

std::shared_ptr<IFieldEvaluator> zeroOutside(std::shared_ptr<IFieldEvaluator> inner,
                                             FieldBox const& box) {
    if (!inner) {
        throw std::invalid_argument("zeroOutside: null evaluator");
    }
    return std::make_shared<ZeroOutsideEvaluator>(std::move(inner), box);
}

}  // namespace SHiP
