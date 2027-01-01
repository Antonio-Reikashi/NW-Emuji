// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <cstdint>

struct PPCInterpreter_t;
using PPCCallableFn = void (*)(PPCInterpreter_t*);

unsigned int RPLLoader_GetCallableAddress(PPCCallableFn fn);
bool RPLLoader_NameCallable(uint64_t id, PPCCallableFn fn);

consteval uint64_t CallableId(const char* s)
{
	uint64_t h = 0xcbf29ce484222325ull;
	for (; *s; s++)
		h = (h ^ (uint8_t)*s) * 0x100000001b3ull;
	return h;
}

template<PPCCallableFn fn, uint64_t id>
struct CallableSite
{
	static inline const bool s_named = RPLLoader_NameCallable(id, fn);
	static unsigned int Address()
	{
		(void)&s_named;
		return RPLLoader_GetCallableAddress(fn);
	}
};

#define RPLLoader_MakePPCCallable(...) (::CallableSite<(__VA_ARGS__), ::CallableId(__FILE_NAME__ ":" #__VA_ARGS__)>::Address())
#define PPCInterpreter_makeCallableExportDepr(...) RPLLoader_MakePPCCallable(__VA_ARGS__)
