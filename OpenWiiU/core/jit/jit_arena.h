// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <cstddef>

namespace nwjit
{
	bool Usable();
	void* Place(const void* code, size_t size);
	void ReleaseAll();
	size_t UsedBytes();
}
