// The parts of the irxme tool.
#pragma once
#include "util.hpp"
#include <irxme/game.hpp>
#include <functional>
#include <optional>

struct StandIn { const char *name; u32 address; int id; };
struct Tests;

// One supported game, see games/games.cpp.
struct Entry {
	const irxme::Game &game;
	std::vector<StandIn> stand_ins;
	std::function<void(Tests &)> checks;
	bool real() const { return game.id[0] != '_'; }
};
extern const std::vector<Entry> all_games;
const Entry &find_game(std::string_view id);

// ---- build.cpp
struct Folders { fs::path build, dist; };
Folders folders(const Entry &);
void build_game(const Entry &);
fs::path build_plugin(const Entry &, const fs::path &source, const fs::path &out);
void build_tests(const Entry &);                   // stand-in programs and test plugins
void build_stand_in(const Entry &);                // the same as programs for PCSX2
std::string align_stack(const std::string &assembly, const std::string &file);

// ---- wad.cpp
Bytes wad_unpack(std::span<const u8>);
Bytes wad_pack(std::span<const u8>);

// ---- console.cpp
void make_console(const fs::path &neutrino, const std::optional<std::string> &mods, const std::string &version, bool with_test);
std::vector<fs::path> own_sources();
std::vector<std::string> build_command(const std::string &compiler, const fs::path &out);
void make_compiler(bool linux_too, const std::optional<fs::path> &windows, const std::optional<fs::path> &dlls);
void check_compiler();

// ---- savings.cpp
std::string small_drives(const irxme::Game &);
void make_small_drivers(const fs::path &neutrino);

// ---- patches.cpp
std::string make_pnach(const irxme::Game &, const Elf &loader, u32 trigger, std::string_view title, std::string_view description);
std::string make_neutrino(const irxme::Game &, const Elf &loader);
std::string make_neutrino_disc(std::string_view base);
bool check_game(const irxme::Game &, const fs::path &elf);

// ---- disc.cpp
int disc_command(std::span<const std::string> arguments);

// ---- iso.cpp
bool has_disc_loader(const irxme::Game &);
void build_disc(const Entry &, const fs::path &image, const fs::path &mods, const fs::path &out, bool only_map = false);
void build_kit(const Entry &, const fs::path &out);      // for the PS3 launcher
fs::path with_core(const Entry &, const fs::path &mods);
void build_disk(const Entry &, const fs::path &mods, const fs::path &out, u32 gigabytes);

// ---- vfs.cpp
int vfs_command(std::span<const std::string> arguments);
void make_overlay(const fs::path &, u32 kilobytes);
bool test_vfs();

// ---- tests.cpp
bool run_tests(const Entry &, const std::optional<fs::path> &reference, bool verbose);
bool test_descriptions();
