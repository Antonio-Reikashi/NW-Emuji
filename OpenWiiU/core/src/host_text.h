// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <cstdint>
#include <string>

namespace nwhost
{
	struct TextRequest
	{
		std::u16string initial;
		std::u16string hint;
		uint32_t maxLength = 0;
		int32_t type = 0;
		int32_t language = 1;
		int32_t region = 2;
	};

	bool TextAsk(const TextRequest& request);
	void TextClose();
	bool TextAnswered();
	bool TextTake(std::u16string& text, bool& cancelled);
}
