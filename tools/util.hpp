// Small things every part of the irxme tool uses.
#pragma once
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <iostream>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;
using u8 = std::uint8_t; using u16 = std::uint16_t; using u32 = std::uint32_t; using u64 = std::uint64_t;
using s32 = std::int32_t; using s64 = std::int64_t;
using Bytes = std::vector<u8>;

struct Error : std::runtime_error { using runtime_error::runtime_error; };
template <class... A> [[noreturn]] void fail(std::format_string<A...> f, A &&...a) { throw Error(std::format(f, std::forward<A>(a)...)); }
template <class... A> void say(std::format_string<A...> f, A &&...a) { std::cout << std::format(f, std::forward<A>(a)...) << '\n' << std::flush; }

fs::path root();                                   // the repository
Bytes load(const fs::path &);
std::string load_text(const fs::path &);
void save(const fs::path &, std::span<const u8>);
void save(const fs::path &, std::string_view);
fs::path temporary_folder();
std::optional<std::string> environment(const char *name);
void set_environment(const char *name, const std::string &value);
fs::path own_program(const char *called);          // the full path of this one
std::vector<std::string> arguments(int argc, char **argv);

// Runs a program without a shell. Returns its output, throws when it fails.
std::string run(const std::vector<std::string> &command);

template <class T> T at(std::span<const u8> d, std::size_t i)
{
	T v;
	if (i + sizeof(T) > d.size()) fail("unexpected end of file");
	std::memcpy(&v, d.data() + i, sizeof(T));
	return v;
}

struct Elf {
	struct Section { std::string name; u32 type, flags, address, offset, size, link, info, align, entry; };
	struct Symbol { std::string name; u32 value; u8 info; u16 section; bool global() const { return info >> 4; } };
	Bytes data;
	u32 entry = 0;
	struct Segment { u32 type, offset, address, file_size, memory_size; };
	std::vector<Segment> segments;
	std::vector<Section> sections;
	std::vector<Symbol> symbols;
	explicit Elf(Bytes d);
	const Section *section(std::string_view name) const;
	Bytes contents(const Section &s) const;
	u32 symbol(std::string_view name) const;        // throws if missing
	bool word(u32 address, u32 &out) const;         // from the segments
};
