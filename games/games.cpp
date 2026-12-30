// Every game the tool knows. To add one, include its files and add a line.
#include "../tools/tool.hpp"
#include "p3fes/game.hpp"
#include "p3fes/test/checks.hpp"
#include "rac1/game.hpp"
#include "rac1/test/checks.hpp"
#include "_synthetic/game.hpp"
#include "_synthetic/test/checks.hpp"

#define ROW(name, address, id) { #name, address, id },

#include "p3fes/test/stand_ins.hpp"
static const std::vector<StandIn> p3fes_stand_ins{ GAME_STAND_INS(ROW) };
#undef GAME_STAND_INS

const std::vector<Entry> all_games{
	{ games::p3fes::game, p3fes_stand_ins, games::p3fes::checks },
	{ games::rac1::game, {}, games::rac1::checks },
	{ games::_synthetic::game, {}, games::_synthetic::checks },
};
