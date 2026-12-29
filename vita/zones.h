// Where a picture's time goes: each android_frame_trace's own time (what is inside another one not counted),
// on the thread that turned them on only.
#pragma once
#include <cstdint>
#include <cstring>
#include <thread>
struct m1_zones
{
	struct zone { const char *name; uint64_t time; unsigned calls; };
	static inline uint64_t (*now)() = nullptr;   // off without it
	static inline std::thread::id owner;
	static inline zone list[48]{};
	static inline int count = 0, depth = 0, stack[32]{};
	static inline uint64_t last = 0;
	static void start(uint64_t (*clock)()) { owner = std::this_thread::get_id(); depth = 0; now = clock; }
	static void stop() { now = nullptr; }
	static void clear() { count = 0; }
	static bool enter(const char *name)
	{
		if (!now || std::this_thread::get_id() != owner || depth >= 32) return false;
		int i = 0;
		while (i < count && list[i].name != name && strcmp(list[i].name, name)) i++;
		if (i == 48) return false;
		if (i == count) list[count++] = { name, 0, 0 };
		const uint64_t t = now();
		if (depth) list[stack[depth - 1]].time += t - last;
		last = t;
		list[i].calls++;
		stack[depth++] = i;
		return true;
	}
	static void leave()
	{
		if (!now || !depth) return;
		const uint64_t t = now();
		list[stack[--depth]].time += t - last;
		last = t;
	}
};
