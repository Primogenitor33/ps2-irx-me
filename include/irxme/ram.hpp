// The .ram file: a plugin that lives in main RAM only. Shared by the build tool,
// the core and the plugin.
#pragma once

namespace irxme {

constexpr unsigned int RAM_MAGIC = 0x314D4152;     // "RAM1"

struct RamFile {                                   // then: image, patches, relocations
	unsigned int magic, api;                       // api: how many of the functions in RamApi the plugin needs
	char game[24];                                 // empty: any game
	unsigned int image, memory;                    // bytes in the file, and in memory with zeroed variables
	unsigned int patches;                          // bytes: {address, bytes, words...}..., 0, 0
	unsigned int relocations;                      // number of RamRelocation
	unsigned int info;                             // where RamInfo is in the image
};
enum RamKind : unsigned int { RAM_WORD, RAM_JUMP, RAM_HIGH, RAM_LOW };
struct RamRelocation {
	unsigned int where;                            // offset from the start of the image, kind in the low two bits
	unsigned int target;                           // offset from the start of the image
};
struct RamRequest { unsigned int at, function, slot; };

struct FileRequest {                               // stays in the plugin's memory until state is FILE_DONE
	char name[64];                                 // below host:
	unsigned int at, size;                         // where the data is or goes to, and how much at most
	unsigned int saving;                           // 0 load, 1 save
	volatile int result;                           // bytes, or a negative error
	volatile unsigned int state;
};
enum FileState : unsigned int { FILE_IDLE, FILE_BUSY, FILE_DONE };

struct RamApi {                                    // what the agent offers. Only ever add at the end
	void (*print)(const char *format, const unsigned int *values, unsigned int count);
	unsigned int (*find)(unsigned int from, unsigned int to, const void *pattern, unsigned int count);
	void (*write_code)(unsigned int to, const void *from, unsigned int bytes);
	void (*file)(FileRequest *);
	int (*publish)(const char *name, unsigned int at);
	unsigned int (*published)(const char *name);
};
constexpr unsigned int RAM_API = sizeof(RamApi) / sizeof(void *);
// What every core has. A plugin that uses more says so with a symbol, irxme_ram_api_<number>, and
// then needs a newer core. The others keep working with an old one.
constexpr unsigned int RAM_API_FIRST = 4;
constexpr int PUBLISHED_NAME = 24, MAX_PUBLISHED = 64;   // with the NUL

struct RamInfo {                                   // in the plugin. Pointers are 32 bits wide everywhere
	const RamApi *api;                             // filled in by the agent
	RamInfo *next;                                 // list of those with a frame function
	void (*start)();
	void (*frame)();
	void (*changed)(unsigned int result);
	RamRequest *requests;                          // hooks the plugin wants; the core places them when it returns
	unsigned int requested, room;
	char *arguments;                               // from plugins.txt
	unsigned int arguments_size;
};

} // namespace irxme
