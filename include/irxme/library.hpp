// The functions irxme.irx exports, in order. The build uses this for the export
// table and for every plugin's imports. Only ever add at the end.
#pragma once
#define IRXME_LIBRARY(X) \
	X(read) X(write) X(fill) X(read_string) X(patch_code) X(alloc) X(reserve) X(free) X(call) X(hook) \
	X(hook_instruction) X(hook_native) X(unhook) X(temporary_string) X(on_frame) X(dropped_events)
