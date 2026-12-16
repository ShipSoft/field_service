// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later
//
// MapIO tests: write/read round trips, rejection of files this reader must
// not interpret, and loading the field regions of a set of magnets.

#include "SHiP/FieldService/FieldMapIO.h"
#include "reference_maps.h"

#include <ROOT/RNTupleModel.hxx>
#include <ROOT/RNTupleWriter.hxx>

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

/// Temp file unique to a test and to this run (concurrent ctest runs share
/// the temp directory), removed on scope exit.
struct TempFile {
    std::filesystem::path path;
    explicit TempFile(char const* name)
        : path(std::filesystem::temp_directory_path() /
               (std::string("field_service_") + name + "_" +
                std::to_string(std::random_device{}()) + ".root")) {}
    ~TempFile() { std::filesystem::remove(path); }
};

void requireEqual(SHiP::FieldMap const& a, SHiP::FieldMap const& b) {
    CHECK(a.name == b.name);
    CHECK(a.grid.min == b.grid.min);
    CHECK(a.grid.max == b.grid.max);
    CHECK(a.grid.n == b.grid.n);
    CHECK(a.symmetry.mirror == b.symmetry.mirror);
    CHECK(a.symmetry.parity == b.symmetry.parity);
    CHECK(a.bx == b.bx);
    CHECK(a.by == b.by);
    CHECK(a.bz == b.bz);
    CHECK(a.provenance.source == b.provenance.source);
    CHECK(a.provenance.comment == b.provenance.comment);
    CHECK(a.provenance.producer == b.provenance.producer);
    CHECK(a.provenance.created_utc == b.provenance.created_utc);
}

/// Values a hand-written file may deviate in.
struct RawOverrides {
    std::uint16_t format_major = SHiP::kFieldMapFormatMajor;
    std::string length_unit = "mm";
    std::string coordinate_system = "cartesian";
};

/// Write the uniform reference map with the v1 schema, bypassing
/// writeFieldMaps so the file can contain what it would refuse to write.
void writeRaw(std::filesystem::path const& path, RawOverrides const& o) {
    auto const m = SHiP::test::uniformMap();
    auto model = ROOT::RNTupleModel::Create();
    *model->MakeField<std::uint16_t>("format_major") = o.format_major;
    *model->MakeField<std::uint16_t>("format_minor") = 0;
    *model->MakeField<std::string>("name") = m.name;
    *model->MakeField<std::string>("coordinate_system") = o.coordinate_system;
    *model->MakeField<std::string>("length_unit") = o.length_unit;
    *model->MakeField<std::string>("field_unit") = "T";
    auto const in_mm = [](SHiP::Vec3<SHiP::Length> const& v) {
        return std::array{v[0].numerical_value_in(SHiP::units::mm),
                          v[1].numerical_value_in(SHiP::units::mm),
                          v[2].numerical_value_in(SHiP::units::mm)};
    };
    *model->MakeField<std::array<double, 3>>("axis_min") = in_mm(m.grid.min);
    *model->MakeField<std::array<double, 3>>("axis_max") = in_mm(m.grid.max);
    *model->MakeField<std::array<std::uint32_t, 3>>("axis_n") = m.grid.n;
    *model->MakeField<std::string>("index_order") = "xyz_z_fastest";
    *model->MakeField<std::vector<float>>("bx") = m.bx;
    *model->MakeField<std::vector<float>>("by") = m.by;
    *model->MakeField<std::vector<float>>("bz") = m.bz;
    *model->MakeField<std::array<bool, 3>>("mirror") = m.symmetry.mirror;
    // uniformMap() has no symmetry: every parity is even (+1).
    *model->MakeField<std::array<std::int8_t, 9>>("parity") = {1, 1, 1, 1, 1, 1, 1, 1, 1};
    *model->MakeField<std::string>("source") = "";
    *model->MakeField<std::string>("comment") = "";
    *model->MakeField<std::string>("producer") = "";
    *model->MakeField<std::string>("created_utc") = "";
    // A field this reader does not know, as a later minor version may add.
    *model->MakeField<float>("future_field") = 42.0f;
    auto writer =
        ROOT::RNTupleWriter::Recreate(std::move(model), SHiP::kFieldMapNTupleName, path.string());
    writer->Fill();
}

}  // namespace

TEST_CASE("FieldMapIO.RoundTripsSeveralMaps", "[field_map_io]") {
    TempFile const tmp("roundtrip");
    auto const maps = SHiP::test::referenceMaps();
    SHiP::writeFieldMaps(tmp.path.string(), maps);

    auto const read = SHiP::readFieldMaps(tmp.path.string());
    REQUIRE(read.size() == maps.size());
    for (std::size_t i = 0; i < maps.size(); ++i) {
        requireEqual(read[i], maps[i]);
    }

    requireEqual(SHiP::readFieldMap(tmp.path.string(), "uniform"), maps[1]);
    CHECK_THROWS_AS(SHiP::readFieldMap(tmp.path.string(), "missing"), std::runtime_error);
}

TEST_CASE("FieldMapIO.FillsMissingProvenance", "[field_map_io]") {
    TempFile const tmp("provenance");
    auto m = SHiP::test::uniformMap();
    m.provenance = {};
    SHiP::writeFieldMaps(tmp.path.string(), std::span{&m, 1});
    auto const read = SHiP::readFieldMap(tmp.path.string(), m.name);
    CHECK_THAT(read.provenance.producer, Catch::Matchers::StartsWith("SHiPFieldService "));
    CHECK(read.provenance.created_utc.size() == std::string("2026-09-29T00:00:00Z").size());
}

TEST_CASE("FieldMapIO.TruncatedValuesStayClose", "[field_map_io]") {
    TempFile const tmp("truncated");
    auto const m = SHiP::test::dipoleMap();
    SHiP::writeFieldMaps(tmp.path.string(), std::span{&m, 1}, {.truncated_bits = 20});
    auto const read = SHiP::readFieldMap(tmp.path.string(), m.name);
    REQUIRE(read.by.size() == m.by.size());
    // 20 bits keep 11 of the 23 mantissa bits: relative error below 2^-11.
    for (std::size_t i = 0; i < m.by.size(); ++i) {
        CHECK_THAT(read.by[i], Catch::Matchers::WithinRel(m.by[i], 1.0f / 2048.0f));
    }
}

TEST_CASE("FieldMapIO.WriterRejectsBadInput", "[field_map_io]") {
    TempFile const tmp("writer_rejects");
    std::vector<SHiP::FieldMap> dup{SHiP::test::uniformMap(), SHiP::test::uniformMap()};
    CHECK_THROWS_AS(SHiP::writeFieldMaps(tmp.path.string(), dup), std::invalid_argument);
    auto bad = SHiP::test::uniformMap();
    bad.bz.clear();
    CHECK_THROWS_AS(SHiP::writeFieldMaps(tmp.path.string(), std::span{&bad, 1}),
                    std::invalid_argument);
}

TEST_CASE("FieldMapIO.ReaderAcceptsUnknownFields", "[field_map_io]") {
    TempFile const tmp("unknown_fields");
    writeRaw(tmp.path, {});
    auto const read = SHiP::readFieldMaps(tmp.path.string());
    REQUIRE(read.size() == 1u);
    CHECK(read[0].by == SHiP::test::uniformMap().by);
}

TEST_CASE("FieldMapIO.ReaderRejectsWhatItCannotInterpret", "[field_map_io]") {
    TempFile const tmp("reader_rejects");
    using Catch::Matchers::ContainsSubstring;

    writeRaw(tmp.path, {.format_major = 2});
    CHECK_THROWS_WITH(SHiP::readFieldMaps(tmp.path.string()), ContainsSubstring("major version 2"));

    writeRaw(tmp.path, {.length_unit = "cm"});
    CHECK_THROWS_WITH(SHiP::readFieldMaps(tmp.path.string()), ContainsSubstring("length_unit"));

    writeRaw(tmp.path, {.coordinate_system = "cylindrical_rz"});
    CHECK_THROWS_WITH(SHiP::readFieldMaps(tmp.path.string()),
                      ContainsSubstring("coordinate_system"));

    CHECK_THROWS_AS(SHiP::readFieldMaps((tmp.path.parent_path() / "no_such_file.root").string()),
                    std::runtime_error);
}

TEST_CASE("FieldMapIO.RegionsShareMapsAndTranslate", "[field_map_io]") {
    TempFile tmp("source");
    auto const maps = SHiP::test::referenceMaps();
    SHiP::writeFieldMaps(tmp.path.string(), maps);

    auto const magnet = [&tmp](char const* name, char const* volume) {
        return SHiP::FieldMapMagnet{.name = name,
                                    .volume_pattern = volume,
                                    .file = tmp.path.string(),
                                    .map = "dipole_quadrant"};
    };
    auto shifted = magnet("MagC", "Shifted");
    shifted.translation = SHiP::test::mm3(0.0, 0.0, 5000.0);
    std::vector<SHiP::FieldMapMagnet> const magnets{magnet("MagA", "MuonShield"),
                                                    magnet("MagB", "Spectrometer"), shifted};

    auto const loaded = SHiP::loadFieldRegions(magnets, {});
    REQUIRE(loaded);
    auto const& regs = *loaded;
    REQUIRE(regs.size() == 3u);
    CHECK(regs[0].name == "MagA");
    CHECK(regs[1].volume_pattern == "Spectrometer");
    // Same (file, map): one evaluator, loaded once.
    CHECK(regs[0].field == regs[1].field);

    // Nothing is kept between calls: a second call reads the map again.
    auto const again = SHiP::loadFieldRegions(magnets, {});
    REQUIRE(again);
    CHECK((*again)[0].field != regs[0].field);

    using namespace mp_units::si::unit_symbols;
    using Catch::Matchers::WithinAbs;
    auto const local = regs[0].field->at(-20.0 * mm, 10.0 * mm, 50.0 * mm);
    auto const global = regs[2].field->at(-20.0 * mm, 10.0 * mm, 5050.0 * mm);
    auto const expected = SHiP::test::dipoleField(-20.0, 10.0, 50.0);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK_THAT(local[c].numerical_value_in(T), WithinAbs(expected[c], 1e-4));
        CHECK_THAT(global[c].numerical_value_in(T), WithinAbs(expected[c], 1e-4));
    }

    SHiP::FieldMapSource const source{*loaded};
    CHECK(source.regions().size() == 3u);
}

TEST_CASE("FieldMapIO.SourceFromAnEmptyListHasNoRegions", "[field_map_io]") {
    // Both forms compiled before the constructor taking regions was added.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    SHiP::FieldMapSource const parenthesised({});
    SHiP::FieldMapSource const braced{{}};
#pragma GCC diagnostic pop
    CHECK(parenthesised.regions().empty());
    CHECK(braced.regions().empty());
}

TEST_CASE("FieldMapIO.RegionsFindBareFilesInGivenDirectories", "[field_map_io]") {
    TempFile const tmp("bare");
    SHiP::writeFieldMaps(tmp.path.string(), SHiP::test::referenceMaps());

    std::vector<SHiP::FieldMapMagnet> const magnets{{.name = "Mag",
                                                     .volume_pattern = "V",
                                                     .file = tmp.path.filename().string(),
                                                     .map = "uniform"}};
    std::vector<std::filesystem::path> const directories{tmp.path.parent_path()};
    CHECK(SHiP::loadFieldRegions(magnets, directories));
}

TEST_CASE("FieldMapIO.RegionErrorsNameTheMagnet", "[field_map_io]") {
    using Catch::Matchers::ContainsSubstring;
    TempFile const tmp("errors");
    SHiP::writeFieldMaps(tmp.path.string(), SHiP::test::referenceMaps());

    std::vector<SHiP::FieldMapMagnet> magnets{
        {.name = "Good", .volume_pattern = "V", .file = tmp.path.string(), .map = "uniform"},
        {.name = "Lost", .volume_pattern = "V", .file = "no_such_file.root", .map = "uniform"}};
    auto const missing_file = SHiP::loadFieldRegions(magnets, {});
    REQUIRE_FALSE(missing_file);
    CHECK_THAT(missing_file.error(), ContainsSubstring("magnet 'Lost'"));
    CHECK_THAT(missing_file.error(), ContainsSubstring("no_such_file.root"));

    magnets[1].file = tmp.path.string();
    magnets[1].map = "no_such_map";
    auto const missing_map = SHiP::loadFieldRegions(magnets, {});
    REQUIRE_FALSE(missing_map);
    CHECK_THAT(missing_map.error(), ContainsSubstring("magnet 'Lost'"));
    CHECK_THAT(missing_map.error(), ContainsSubstring("no_such_map"));
}
