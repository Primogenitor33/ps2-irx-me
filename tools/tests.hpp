// What the general tests and a game's own checks.hpp share.
#pragma once
#include "sim.hpp"
#include "tool.hpp"

struct Tests {
	const Entry &entry;
	const irxme::Game &game;
	std::optional<fs::path> reference;             // an original pnach to compare with
	bool verbose;
	int failed = 0;
	std::set<std::string> string_functions{ "inner" };
	fs::path build, dist, early, late;
	std::string folder;                            // "irxme/<id>"

	Tests(const Entry &e, std::optional<fs::path> ref, bool v);
	void expect(std::string_view name, bool ok, const std::string &info = {});
	Machine machine(const fs::path &host, std::string_view scenario, const fs::path &pnach, bool is_reference = false) const;
	// A folder as it would be next to the game.
	fs::path host(std::string_view plugins, const std::vector<std::string> &files = {}) const;
};
// Calls the game made, without the loader's own and with paths in one spelling.
std::vector<GameCall> normal(const std::vector<GameCall> &);
std::string text(const std::vector<GameCall> &);
std::function<bool(Machine &)> reboot_after(std::size_t calls);
