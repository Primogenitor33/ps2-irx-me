// EE code that is built into an .irx and goes wherever there is room. Shared by the
// SDK and the build tool, which tries it out at a second address.
#pragma once

namespace irxme {

// The code is linked for address 0, with a list of the places that depend on the real one. Two bytes
// for each, because the list takes IOP memory: words since the last place, and the kind in the low two bits.
enum MoveKind : unsigned int { MOVE_WORD, MOVE_JUMP, MOVE_LOW, MOVE_HIGH };
constexpr unsigned int MOVE_END = 0xFFFF, MOVE_ON = 0xFFFE;     // MOVE_ON: nothing here, go on MOVE_FAR words
constexpr unsigned int MOVE_FAR = 0x3FFE;
// After MOVE_HIGH comes the low half of the address: it decides how the upper half is rounded.

inline void move_code(void *image, const unsigned short *list, unsigned int base)
{
	using Word [[gnu::may_alias]] = unsigned int;
	Word *w = static_cast<Word *>(image);
	for (; *list != MOVE_END; list++) {
		if (*list == MOVE_ON) { w += MOVE_FAR; continue; }
		w += *list >> 2;
		switch (*list & 3) {
		case MOVE_WORD: *w += base; break;
		case MOVE_JUMP: *w = (*w & 0xFC000000) | ((*w + (base >> 2)) & 0x03FFFFFF); break;
		case MOVE_LOW: *w = (*w & 0xFFFF0000) | ((*w + base) & 0xFFFF); break;
		default: {
			const unsigned int low = *++list, target = (*w << 16) + low - ((low & 0x8000) << 1);
			*w = (*w & 0xFFFF0000) | ((target + base + 0x8000) >> 16);
		}
		}
	}
}

} // namespace irxme
