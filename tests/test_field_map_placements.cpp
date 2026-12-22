// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later
//
// Placement manifest tests: locating a manifest, reading it and its map
// files, building a FieldMapSource from it, and rejecting malformed input.

#include "SHiP/FieldService/FieldMapIO.h"
#include "reference_maps.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace {

/// A share/field directory unique to a test and to this run, holding the
/// reference maps, removed on scope exit.
struct FieldDir {
    std::filesystem::path root;
    std::filesystem::path dir;
    explicit FieldDir(char const* name)
        : root(std::filesystem::temp_directory_path() /
               (std::string("field_service_placements_") + name + "_" +
                std::to_string(std::random_device{}()))),
          dir(root / "share" / "field") {
        std::filesystem::create_directories(dir);
        SHiP::writeFieldMaps((dir / "reference.root").string(), SHiP::test::referenceMaps());
    }
    FieldDir(FieldDir const&) = delete;
    FieldDir& operator=(FieldDir const&) = delete;
    FieldDir(FieldDir&&) = delete;
    FieldDir& operator=(FieldDir&&) = delete;
    ~FieldDir() { std::filesystem::remove_all(root); }

    [[nodiscard]] std::string write(std::string const& content,
                                    char const* file = "placements.json") const {
        auto const path = dir / file;
        std::ofstream{path} << content;
        return path.string();
    }
};

/// Points SHIPFIELD_ROOT at `root` and changes into `cwd`; restores both on
/// scope exit, also when the test throws.
class ProcessStateGuard {
   public:
    ProcessStateGuard(std::filesystem::path const& root, std::filesystem::path const& cwd)
        : cwd_(std::filesystem::current_path()) {
        if (auto const* old = std::getenv("SHIPFIELD_ROOT")) {
            root_ = old;
        }
        ::setenv("SHIPFIELD_ROOT", root.c_str(), 1);
        std::filesystem::current_path(cwd);
    }
    ProcessStateGuard(ProcessStateGuard const&) = delete;
    ProcessStateGuard& operator=(ProcessStateGuard const&) = delete;
    ProcessStateGuard(ProcessStateGuard&&) = delete;
    ProcessStateGuard& operator=(ProcessStateGuard&&) = delete;
    ~ProcessStateGuard() {
        std::error_code ec;
        std::filesystem::current_path(cwd_, ec);
        if (root_) {
            ::setenv("SHIPFIELD_ROOT", root_->c_str(), 1);
        } else {
            ::unsetenv("SHIPFIELD_ROOT");
        }
    }

   private:
    std::filesystem::path cwd_;
    std::optional<std::string> root_;
};

std::string const kManifest = R"({
  "format_version": 1,
  "geometry": {"package": "shipgeometry", "version": "0.2.1"},
  "maps": {
    "dipole_quadrant": {"file": "reference.root", "symmetry": "quadrant_dipole"},
    "uniform": {"file": "reference.root"}
  },
  "magnets": [
    {"name": "Shield", "volume_pattern": "/SHiP/muon_shield",
     "map": "dipole_quadrant", "translation": [0, 0, 2040]},
    {"name": "Spectrometer", "volume_pattern": "/SHiP/magnet", "map": "uniform",
     "future_key": "ignored"}
  ],
  "future_key": {"also": "ignored"}
})";

/// `kManifest` with the first magnet entry replaced by `magnet`.
std::string withMagnet(std::string const& magnet) {
    return R"({"format_version": 1,
               "maps": {"dipole_quadrant": {"file": "reference.root"}},
               "magnets": [)" +
           magnet + "]}";
}

}  // namespace

TEST_CASE("Placements.ReadsMagnetsAndGeometry", "[placements]") {
    FieldDir const fd("read");
    auto const p = SHiP::readPlacements(fd.write(kManifest));
    REQUIRE(p);

    CHECK(p->geometry_package == "shipgeometry");
    CHECK(p->geometry_version == "0.2.1");
    REQUIRE(p->magnets.size() == 2u);
    CHECK(p->magnets[0].name == "Shield");
    CHECK(p->magnets[0].volume_pattern == "/SHiP/muon_shield");
    CHECK(p->magnets[0].map == "dipole_quadrant");
    CHECK(p->magnets[0].translation == SHiP::test::mm3(0.0, 0.0, 2040.0));
    // Map files are taken from the manifest's directory.
    auto const expected_file = std::filesystem::canonical(fd.dir / "reference.root");
    CHECK(std::filesystem::path(p->magnets[0].file) == expected_file);
    // Omitted translation means the origins coincide.
    CHECK(p->magnets[1].translation == SHiP::test::mm3(0.0, 0.0, 0.0));
}

TEST_CASE("Placements.FindsBareNameInGivenDirectories", "[placements]") {
    FieldDir const fd("bare");
    (void)fd.write(kManifest);
    FieldDir const other("bare_other");
    (void)other.write(kManifest, "other.json");

    std::vector<std::filesystem::path> const directories{fd.dir, other.dir};
    auto const first = SHiP::findFieldMapFile("placements.json", directories);
    REQUIRE(first);
    CHECK(*first == std::filesystem::canonical(fd.dir / "placements.json"));
    // Only the filename is looked up, and later directories are searched too.
    auto const second = SHiP::findFieldMapFile("some/where/other.json", directories);
    REQUIRE(second);
    CHECK(*second == std::filesystem::canonical(other.dir / "other.json"));
    // reference.root is in both: the first directory wins.
    auto const shared = SHiP::findFieldMapFile("reference.root", directories);
    REQUIRE(shared);
    CHECK(*shared == std::filesystem::canonical(fd.dir / "reference.root"));

    auto const p = SHiP::readPlacements(*first);
    REQUIRE(p);
    REQUIRE(p->magnets.size() == 2u);
    CHECK(std::filesystem::exists(p->magnets[0].file));
}

TEST_CASE("Placements.AnExistingPathNeedsNoDirectories", "[placements]") {
    FieldDir const fd("existing");
    auto const manifest = fd.write(kManifest);
    auto const found = SHiP::findFieldMapFile(manifest, {});
    REQUIRE(found);
    CHECK(*found == std::filesystem::canonical(manifest));
}

TEST_CASE("Placements.AMissingFileNamesWhereItLooked", "[placements]") {
    using Catch::Matchers::ContainsSubstring;
    FieldDir const fd("missing");

    std::vector<std::filesystem::path> const directories{fd.dir};
    auto const searched = SHiP::findFieldMapFile("no_such_map.root", directories);
    REQUIRE_FALSE(searched);
    CHECK_THAT(searched.error(), ContainsSubstring("no_such_map.root"));
    CHECK_THAT(searched.error(), ContainsSubstring(fd.dir.string()));

    auto const nowhere = SHiP::findFieldMapFile("no_such_map.root", {});
    REQUIRE_FALSE(nowhere);
    CHECK_THAT(nowhere.error(), ContainsSubstring("no directories"));
}

TEST_CASE("Placements.AnAbsolutePathIsNotLookedUpElsewhere", "[placements]") {
    using Catch::Matchers::ContainsSubstring;
    FieldDir const fd("bundle");
    FieldDir const other("bundle_other");
    auto const manifest = SHiP::readPlacements(fd.write(kManifest));
    REQUIRE(manifest);
    std::filesystem::remove(fd.dir / "reference.root");

    // The other directory has a reference.root, but not this manifest's.
    std::vector<std::filesystem::path> const directories{other.dir};
    REQUIRE(SHiP::findFieldMapFile("reference.root", directories));
    auto const regions = SHiP::loadFieldRegions(manifest->magnets, directories);
    REQUIRE_FALSE(regions);
    CHECK_THAT(regions.error(), ContainsSubstring("magnet 'Shield'"));
    CHECK_THAT(regions.error(), ContainsSubstring("reference.root"));
}

TEST_CASE("Placements.APathThatCannotBeExaminedIsAnError", "[placements]") {
    using Catch::Matchers::ContainsSubstring;
    FieldDir const fd("examine");
    std::vector<std::filesystem::path> const directories{fd.dir};

    // A component longer than NAME_MAX fails with ENAMETOOLONG, also for root.
    auto const as_given =
        SHiP::findFieldMapFile(std::string(5000, 'x') + "/reference.root", directories);
    REQUIRE_FALSE(as_given);
    CHECK_THAT(as_given.error(), ContainsSubstring("cannot examine"));

    std::vector<std::filesystem::path> const bad_first{std::string(5000, 'x'), fd.dir};
    auto const in_directory = SHiP::findFieldMapFile("reference.root", bad_first);
    REQUIRE_FALSE(in_directory);
    CHECK_THAT(in_directory.error(), ContainsSubstring("cannot examine"));
}

namespace {

/// Sets or unsets an environment variable; restores it on scope exit.
class EnvironmentGuard {
   public:
    EnvironmentGuard(char const* name, char const* value) : name_(name) {
        // NOLINTNEXTLINE(concurrency-mt-unsafe): the test is single-threaded
        if (auto const* old = std::getenv(name)) {
            old_ = old;
        }
        set(value);
    }
    EnvironmentGuard(EnvironmentGuard const&) = delete;
    EnvironmentGuard& operator=(EnvironmentGuard const&) = delete;
    EnvironmentGuard(EnvironmentGuard&&) = delete;
    EnvironmentGuard& operator=(EnvironmentGuard&&) = delete;
    ~EnvironmentGuard() { set(old_ ? old_->c_str() : nullptr); }

   private:
    void set(char const* value) const {
        // NOLINTBEGIN(concurrency-mt-unsafe): the test is single-threaded
        if (value != nullptr) {
            ::setenv(name_, value, 1);
        } else {
            ::unsetenv(name_);
        }
        // NOLINTEND(concurrency-mt-unsafe)
    }
    char const* name_;
    std::optional<std::string> old_;
};

}  // namespace

TEST_CASE("Placements.EnvironmentGivesTheInstalledMapDirectory", "[placements]") {
    FieldDir const fd("env");
    FieldDir const conda("conda");
    // Run from elsewhere, so the directory can only come from the env var.
    ProcessStateGuard const guard(fd.root, fd.root);

    SECTION("SHIPFIELD_ROOT alone") {
        EnvironmentGuard const prefix("CONDA_PREFIX", nullptr);
        auto const directories = SHiP::fieldMapDirectoriesFromEnvironment();
        REQUIRE(directories.size() == 1u);
        CHECK(directories[0] == fd.dir);
    }
    SECTION("CONDA_PREFIX alone, as in an installed environment") {
        EnvironmentGuard const root("SHIPFIELD_ROOT", nullptr);
        EnvironmentGuard const prefix("CONDA_PREFIX", conda.root.c_str());
        auto const directories = SHiP::fieldMapDirectoriesFromEnvironment();
        REQUIRE(directories.size() == 1u);
        CHECK(directories[0] == conda.dir);
    }
    SECTION("SHIPFIELD_ROOT comes first") {
        EnvironmentGuard const prefix("CONDA_PREFIX", conda.root.c_str());
        auto const directories = SHiP::fieldMapDirectoriesFromEnvironment();
        REQUIRE(directories.size() == 2u);
        CHECK(directories[0] == fd.dir);
        CHECK(directories[1] == conda.dir);
    }
    SECTION("the same prefix is listed once") {
        EnvironmentGuard const prefix("CONDA_PREFIX", fd.root.c_str());
        CHECK(SHiP::fieldMapDirectoriesFromEnvironment().size() == 1u);
    }
    SECTION("unset or empty variables are skipped") {
        EnvironmentGuard const root("SHIPFIELD_ROOT", "");
        EnvironmentGuard const prefix("CONDA_PREFIX", nullptr);
        CHECK(SHiP::fieldMapDirectoriesFromEnvironment().empty());
    }
}

TEST_CASE("Placements.FeedFieldMapSource", "[placements]") {
    FieldDir const fd("source");
    (void)fd.write(kManifest);
    // The chain a consumer runs: locate the manifest, read it, load its maps.
    std::vector<std::filesystem::path> const directories{fd.dir};
    auto const manifest = SHiP::findFieldMapFile("placements.json", directories);
    auto const placements = manifest.and_then(SHiP::readPlacements);
    auto regions = placements.and_then(
        [&](auto const& p) { return SHiP::loadFieldRegions(p.magnets, directories); });
    REQUIRE(regions);
    SHiP::FieldMapSource const src{std::move(*regions)};
    auto const& regs = src.regions();
    REQUIRE(regs.size() == 2u);
    CHECK(regs[0].name == "Shield");

    using namespace mp_units::si::unit_symbols;
    using Catch::Matchers::WithinAbs;
    auto const b = regs[0].field->at(-20.0 * mm, 10.0 * mm, 2090.0 * mm);
    auto const expected = SHiP::test::dipoleField(-20.0, 10.0, 50.0);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK_THAT(b[c].numerical_value_in(T), WithinAbs(expected[c], 1e-4));
    }
}

TEST_CASE("Placements.RejectsMalformedManifests", "[placements]") {
    FieldDir const fd("reject");
    using Catch::Matchers::ContainsSubstring;
    auto const rejects = [&](std::string const& content, std::string const& what) {
        auto const p = SHiP::readPlacements(fd.write(content));
        REQUIRE_FALSE(p);
        CHECK_THAT(p.error(), ContainsSubstring(what));
    };

    rejects("{ not json", "not valid JSON");
    // Valid JSON, but the number does not fit a double.
    rejects(R"({"x": 1e1000})", "placements.json: cannot read JSON");
    rejects("[]", "top level must be an object");
    rejects(R"({"maps": {}, "magnets": []})", "format_version");
    rejects(R"({"format_version": 4294967297, "maps": {}, "magnets": [{}]})",
            "unsupported format_version 4294967297");
    rejects(R"({"format_version": 2, "maps": {}, "magnets": [{}]})",
            "unsupported format_version 2");
    rejects(R"({"format_version": 1, "magnets": [{}]})", "'maps'");
    rejects(R"({"format_version": 1, "maps": {}, "magnets": []})", "'magnets'");
    rejects(R"({"format_version": 1, "geometry": "0.2.1", "maps": {}, "magnets": [{}]})",
            "'geometry' must be an object");

    auto const magnet = [](std::string const& extra) {
        return R"({"name": "M", "volume_pattern": "/V", "map": "dipole_quadrant")" + extra + "}";
    };
    rejects(withMagnet(R"({"volume_pattern": "/V", "map": "dipole_quadrant"})"), "'name'");
    rejects(withMagnet(R"({"name": "", "volume_pattern": "/V", "map": "dipole_quadrant"})"),
            "'name'");
    rejects(withMagnet(R"({"name": "M", "map": "dipole_quadrant"})"), "'volume_pattern'");
    rejects(withMagnet(R"({"name": "M", "volume_pattern": "/V", "map": "nope"})"),
            "map 'nope' is not listed");
    rejects(withMagnet(magnet(R"(, "translation": [0, 0])")), "needs 3 numbers");
    rejects(withMagnet(magnet(R"(, "translation": [0, "0", 0])")), "finite numbers");
    rejects(withMagnet(magnet(R"(, "translation": 5)")), "needs 3 numbers");
    rejects(withMagnet(magnet("") + "," + magnet("")), "duplicate magnet name 'M'");
    rejects(R"({"format_version": 1, "maps": {"dipole_quadrant": {}},
                "magnets": [{"name": "M", "volume_pattern": "/V", "map": "dipole_quadrant"}]})",
            "maps.dipole_quadrant: 'file'");

    auto const missing = SHiP::readPlacements(fd.dir / "missing.json");
    REQUIRE_FALSE(missing);
    CHECK_THAT(missing.error(), ContainsSubstring("missing.json"));
}

// The pre-0.7 entry points still work until they are removed.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
TEST_CASE("Placements.DeprecatedEntryPointsResolveUnderShipfieldRoot", "[placements]") {
    FieldDir const fd("deprecated");
    (void)fd.write(kManifest);
    ProcessStateGuard const guard(fd.root, fd.root);

    auto const p = SHiP::readFieldMapPlacements("placements.json");
    REQUIRE(p.magnets.size() == 2u);
    CHECK(SHiP::resolveFieldMapPath("reference.root") ==
          std::filesystem::canonical(fd.dir / "reference.root").string());

    SHiP::FieldMapSource const src{p.magnets};
    REQUIRE(src.regions().size() == 2u);
    CHECK(SHiP::loadFieldMap("reference.root", "uniform") != nullptr);

    // Sources share evaluators while one is alive. The second magnet is not
    // translated, so its region holds the cached evaluator itself.
    SHiP::FieldMapSource const again{p.magnets};
    CHECK(again.regions()[1].field == src.regions()[1].field);

    // An absolute path that does not exist is looked up by its filename.
    CHECK(SHiP::resolveFieldMapPath("/no/such/dir/reference.root") ==
          std::filesystem::canonical(fd.dir / "reference.root").string());

    CHECK_THROWS_AS(SHiP::readFieldMapPlacements("no_such_manifest.json"), std::runtime_error);
    CHECK_THROWS_AS(SHiP::resolveFieldMapPath("no_such_map.root"), std::runtime_error);
}
#pragma GCC diagnostic pop
