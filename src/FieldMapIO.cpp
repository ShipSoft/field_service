// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "SHiP/FieldService/FieldMapIO.h"

#include <ROOT/RError.hxx>
#include <ROOT/RField.hxx>
#include <ROOT/RNTupleModel.hxx>
#include <ROOT/RNTupleReader.hxx>
#include <ROOT/RNTupleWriter.hxx>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <filesystem>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <ranges>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace SHiP {

namespace {

// Enumerated string values defined by format 1.x.
constexpr char const* kCartesian = "cartesian";
constexpr char const* kMillimetre = "mm";
constexpr char const* kTesla = "T";
constexpr char const* kZFastest = "xyz_z_fastest";

/// `parity` as the file stores it: the 3×3 matrix row by row.
using StoredParity = std::array<std::int8_t, 9>;

StoredParity to_stored(FieldMapSymmetry::Matrix const& parity) {
    StoredParity stored{};
    std::ranges::copy(parity | std::views::join |
                          std::views::transform([](Parity p) { return std::to_underlying(p); }),
                      stored.begin());
    return stored;
}

/// Unknown values come through as they are, for validate() to reject.
FieldMapSymmetry::Matrix from_stored(StoredParity const& stored) {
    auto parity = FieldMapSymmetry{}.parity;
    auto flat = parity | std::views::join;
    std::ranges::copy(
        stored | std::views::transform([](std::int8_t v) { return static_cast<Parity>(v); }),
        flat.begin());
    return parity;
}

/// Grid bounds as the file stores them: doubles in mm.
using StoredLengths = std::array<double, 3>;

StoredLengths to_stored(Vec3<Length> const& v) {
    return {v[0].numerical_value_in(units::mm), v[1].numerical_value_in(units::mm),
            v[2].numerical_value_in(units::mm)};
}

Vec3<Length> from_stored(StoredLengths const& v) {
    return {v[0] * units::mm, v[1] * units::mm, v[2] * units::mm};
}

[[noreturn]] void fail(std::string const& path, std::string const& what) {
    throw std::runtime_error(path + ": " + what);
}

std::unique_ptr<ROOT::RNTupleReader> open_reader(std::string const& path) {
    try {
        return ROOT::RNTupleReader::Open(kFieldMapNTupleName, path);
    } catch (ROOT::RException const& e) {
        fail(path, std::string("not a SHiP field-map file: ") + e.what());
    }
}

/// Read all maps in `path`, or only the one named `*only`.
std::vector<FieldMap> read_maps(std::string const& path, std::string const* only) {
    auto reader = open_reader(path);
    try {
        // Check the version before touching anything else: a future major
        // version may have renamed or dropped the other fields.
        auto format_major = reader->GetView<std::uint16_t>("format_major");
        for (auto const i : reader->GetEntryRange()) {
            if (format_major(i) != kFieldMapFormatMajor) {
                fail(path, "unsupported field-map format major version " +
                               std::to_string(format_major(i)) + " (this reader supports " +
                               std::to_string(kFieldMapFormatMajor) + ")");
            }
        }

        auto name = reader->GetView<std::string>("name");
        auto coordinate_system = reader->GetView<std::string>("coordinate_system");
        auto length_unit = reader->GetView<std::string>("length_unit");
        auto field_unit = reader->GetView<std::string>("field_unit");
        auto index_order = reader->GetView<std::string>("index_order");
        auto axis_min = reader->GetView<StoredLengths>("axis_min");
        auto axis_max = reader->GetView<StoredLengths>("axis_max");
        auto axis_n = reader->GetView<std::array<std::uint32_t, 3>>("axis_n");
        auto mirror = reader->GetView<std::array<bool, 3>>("mirror");
        auto parity = reader->GetView<StoredParity>("parity");
        auto bx = reader->GetView<std::vector<float>>("bx");
        auto by = reader->GetView<std::vector<float>>("by");
        auto bz = reader->GetView<std::vector<float>>("bz");
        auto source = reader->GetView<std::string>("source");
        auto comment = reader->GetView<std::string>("comment");
        auto producer = reader->GetView<std::string>("producer");
        auto created_utc = reader->GetView<std::string>("created_utc");

        std::vector<FieldMap> maps;
        for (auto i : reader->GetEntryRange()) {
            if (only && name(i) != *only) {
                continue;
            }
            auto const expect = [&](std::string const& field, std::string const& value,
                                    char const* wanted) {
                if (value != wanted) {
                    fail(path, "map '" + name(i) + "': " + field + " is '" + value +
                                   "', this reader supports only '" + wanted + "'");
                }
            };
            expect("coordinate_system", coordinate_system(i), kCartesian);
            expect("length_unit", length_unit(i), kMillimetre);
            expect("field_unit", field_unit(i), kTesla);
            expect("index_order", index_order(i), kZFastest);

            FieldMap m;
            m.name = name(i);
            m.grid = {
                .min = from_stored(axis_min(i)), .max = from_stored(axis_max(i)), .n = axis_n(i)};
            m.symmetry = {.mirror = mirror(i), .parity = from_stored(parity(i))};
            m.bx = bx(i);
            m.by = by(i);
            m.bz = bz(i);
            m.provenance = {.source = source(i),
                            .comment = comment(i),
                            .producer = producer(i),
                            .created_utc = created_utc(i)};
            if (auto const ok = checkFieldMap(m); !ok) {
                fail(path, ok.error());
            }
            maps.push_back(std::move(m));
        }
        return maps;
    } catch (ROOT::RException const& e) {
        fail(path, std::string("malformed field-map file: ") + e.what());
    }
}

std::string now_utc() {
    return std::format("{:%FT%TZ}",
                       std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()));
}

}  // namespace

std::vector<FieldMap> readFieldMaps(std::string const& path) {
    return read_maps(path, nullptr);
}

FieldMap readFieldMap(std::string const& path, std::string const& name) {
    auto maps = read_maps(path, &name);
    if (maps.empty()) {
        fail(path, "no field map named '" + name + "'");
    }
    return std::move(maps.front());
}

void writeFieldMaps(std::string const& path, std::span<FieldMap const> maps,
                    FieldMapWriteOptions const& options) {
    std::set<std::string> names;
    for (auto const& m : maps) {
        validate(m);
        if (!names.insert(m.name).second) {
            throw std::invalid_argument("duplicate field map name '" + m.name + "'");
        }
    }

    auto model = ROOT::RNTupleModel::Create();
    model->SetDescription("SHiP field map format " + std::to_string(kFieldMapFormatMajor) + "." +
                          std::to_string(kFieldMapFormatMinor) +
                          " (see field_service docs/field_map_format.md)");
    auto const format_major = model->MakeField<std::uint16_t>("format_major");
    auto const format_minor = model->MakeField<std::uint16_t>("format_minor");
    auto const name = model->MakeField<std::string>("name");
    auto const coordinate_system = model->MakeField<std::string>("coordinate_system");
    auto const length_unit = model->MakeField<std::string>("length_unit");
    auto const field_unit = model->MakeField<std::string>("field_unit");
    auto const axis_min = model->MakeField<StoredLengths>("axis_min");
    auto const axis_max = model->MakeField<StoredLengths>("axis_max");
    auto const axis_n = model->MakeField<std::array<std::uint32_t, 3>>("axis_n");
    auto const index_order = model->MakeField<std::string>("index_order");
    auto const bx = model->MakeField<std::vector<float>>("bx");
    auto const by = model->MakeField<std::vector<float>>("by");
    auto const bz = model->MakeField<std::vector<float>>("bz");
    auto const mirror = model->MakeField<std::array<bool, 3>>("mirror");
    auto const parity = model->MakeField<StoredParity>("parity");
    auto const source = model->MakeField<std::string>("source");
    auto const comment = model->MakeField<std::string>("comment");
    auto const producer = model->MakeField<std::string>("producer");
    auto const created_utc = model->MakeField<std::string>("created_utc");

    if (options.truncated_bits != 0) {
        for (auto const* component : {"bx", "by", "bz"}) {
            auto* item = model->GetMutableField(component).GetMutableSubfields().front();
            // Throws for bit counts outside what Real32Trunc supports.
            dynamic_cast<ROOT::RField<float>&>(*item).SetTruncated(options.truncated_bits);
        }
    }

    auto writer = ROOT::RNTupleWriter::Recreate(std::move(model), kFieldMapNTupleName, path);
    auto const created = now_utc();
    for (auto const& m : maps) {
        *format_major = kFieldMapFormatMajor;
        *format_minor = kFieldMapFormatMinor;
        *name = m.name;
        *coordinate_system = kCartesian;
        *length_unit = kMillimetre;
        *field_unit = kTesla;
        *axis_min = to_stored(m.grid.min);
        *axis_max = to_stored(m.grid.max);
        *axis_n = m.grid.n;
        *index_order = kZFastest;
        *bx = m.bx;
        *by = m.by;
        *bz = m.bz;
        *mirror = m.symmetry.mirror;
        *parity = to_stored(m.symmetry.parity);
        *source = m.provenance.source;
        *comment = m.provenance.comment;
        *producer = m.provenance.producer.empty() ? "SHiPFieldService " SHIPFIELD_VERSION
                                                  : m.provenance.producer;
        *created_utc = m.provenance.created_utc.empty() ? created : m.provenance.created_utc;
        writer->Fill();
    }
}

std::shared_ptr<IFieldEvaluator> loadFieldMap(std::string const& file, std::string const& map) {
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    auto const resolved = resolveFieldMapPath(file);
#pragma GCC diagnostic pop

    // Magnets may share a map; hand out one evaluator per (file, map) so the
    // (potentially large) grid is held in memory only once.
    static std::mutex cache_mutex;
    static std::map<std::pair<std::string, std::string>, std::weak_ptr<IFieldEvaluator>> cache;
    std::scoped_lock const lock{cache_mutex};
    auto const key = std::pair{resolved, map};
    if (auto const it = cache.find(key); it != cache.end()) {
        if (auto cached = it->second.lock()) {
            return cached;
        }
    }

    auto eval = makeFieldEvaluator(readFieldMap(resolved, map));
    cache[key] = eval;
    return eval;
}

std::expected<std::vector<FieldRegion>, std::string> loadFieldRegions(
    std::span<FieldMapMagnet const> magnets, std::span<std::filesystem::path const> directories) {
    // One evaluator per (file, map) of this call, shared by the magnets that
    // name it.
    std::map<std::pair<std::filesystem::path, std::string>, std::shared_ptr<IFieldEvaluator>>
        loaded;
    std::vector<FieldRegion> regions;
    regions.reserve(magnets.size());

    for (auto const& magnet : magnets) {
        auto const file = findFieldMapFile(magnet.file, directories);
        if (!file) {
            return std::unexpected{"magnet '" + magnet.name + "': " + file.error()};
        }
        // The readers and the evaluator factories report bad input by throwing.
        try {
            auto& evaluator = loaded[{*file, magnet.map}];
            if (!evaluator) {
                evaluator = makeFieldEvaluator(readFieldMap(file->string(), magnet.map));
            }
            regions.push_back({.name = magnet.name,
                               .volume_pattern = magnet.volume_pattern,
                               .field = translated(evaluator, magnet.translation)});
        } catch (std::exception const& e) {
            return std::unexpected{"magnet '" + magnet.name + "': " + e.what()};
        }
    }
    return regions;
}

// The deprecated constructor is built on the deprecated loader until both go.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
FieldMapSource::FieldMapSource(std::vector<MagnetConfig> magnets)
    : regions_{magnets | std::views::as_rvalue | std::views::transform([](MagnetConfig m) {
                   return FieldRegion{
                       .name = std::move(m.name),
                       .volume_pattern = std::move(m.volume_pattern),
                       .field = translated(loadFieldMap(m.file, m.map), m.translation),
                   };
               }) |
               std::ranges::to<std::vector>()} {}
#pragma GCC diagnostic pop

}  // namespace SHiP
