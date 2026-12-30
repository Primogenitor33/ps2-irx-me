// The game being built for. The build passes -DIRXME_GAME=<id>.
#pragma once
#include <irxme/game.hpp>
#define IRXME_STR_(x) #x
#define IRXME_STR(x) IRXME_STR_(x)
#define IRXME_GAME_HEADER_(x) <x/game.hpp>
#define IRXME_GAME_HEADER(x) IRXME_GAME_HEADER_(x)
#include IRXME_GAME_HEADER(IRXME_GAME)
#define IRXME_GAME_ID IRXME_STR(IRXME_GAME)
namespace irxme { inline constexpr const Game &game = games::IRXME_GAME::game; }
