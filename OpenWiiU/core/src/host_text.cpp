// SPDX-License-Identifier: MPL-2.0
#include "host_text.h"
#include "wiiu_core.h"
#include <atomic>
#include <mutex>

namespace
{
	std::mutex s_textMutex;
	std::atomic<wiiuc_text_fn> s_textFn{nullptr};
	std::atomic<void*> s_textCtx{nullptr};
	bool s_waiting = false;
	bool s_hasAnswer = false;
	bool s_cancelled = false;
	std::u16string s_answer;
	std::atomic<bool> s_answered{false};

	std::string ToUTF8(const std::u16string& in)
	{
		std::string out;
		out.reserve(in.size() * 3);
		for (size_t i = 0; i < in.size(); i++)
		{
			uint32_t c = in[i];
			if (c >= 0xD800 && c <= 0xDBFF && i + 1 < in.size() && in[i + 1] >= 0xDC00 && in[i + 1] <= 0xDFFF)
			{
				c = 0x10000 + ((c - 0xD800) << 10) + (in[i + 1] - 0xDC00);
				i++;
			}
			else if (c >= 0xD800 && c <= 0xDFFF)
				c = 0xFFFD;
			if (c < 0x80)
				out += char(c);
			else if (c < 0x800)
			{
				out += char(0xC0 | (c >> 6));
				out += char(0x80 | (c & 0x3F));
			}
			else if (c < 0x10000)
			{
				out += char(0xE0 | (c >> 12));
				out += char(0x80 | ((c >> 6) & 0x3F));
				out += char(0x80 | (c & 0x3F));
			}
			else
			{
				out += char(0xF0 | (c >> 18));
				out += char(0x80 | ((c >> 12) & 0x3F));
				out += char(0x80 | ((c >> 6) & 0x3F));
				out += char(0x80 | (c & 0x3F));
			}
		}
		return out;
	}

	std::u16string ToUTF16(const char* in)
	{
		std::u16string out;
		const auto* p = reinterpret_cast<const unsigned char*>(in);
		while (*p)
		{
			uint32_t c = *p;
			int extra = 0;
			if (c >= 0xF0 && c < 0xF8) { c &= 0x07; extra = 3; }
			else if (c >= 0xE0) { c &= 0x0F; extra = 2; }
			else if (c >= 0xC0) { c &= 0x1F; extra = 1; }
			else if (c >= 0x80) { c = 0xFFFD; }
			p++;
			for (int k = 0; k < extra; k++)
			{
				if ((*p & 0xC0) != 0x80)
				{
					c = 0xFFFD;
					extra = 0;
					break;
				}
				c = (c << 6) | (*p & 0x3F);
				p++;
			}
			if (c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF))
				c = 0xFFFD;
			if (c >= 0x10000)
			{
				c -= 0x10000;
				out += char16_t(0xD800 + (c >> 10));
				out += char16_t(0xDC00 + (c & 0x3FF));
			}
			else
				out += char16_t(c);
		}
		return out;
	}
}

namespace nwhost
{
	bool TextAsk(const TextRequest& request)
	{
		wiiuc_text_fn fn = s_textFn.load();
		if (!fn)
			return false;
		{
			std::lock_guard l(s_textMutex);
			s_waiting = true;
			s_hasAnswer = false;
			s_answered = false;
		}
		std::string initial = ToUTF8(request.initial), hint = ToUTF8(request.hint);
		wiiuc_text_request raw{};
		raw.initial = initial.c_str();
		raw.hint = hint.c_str();
		raw.max_length = request.maxLength;
		raw.type = request.type;
		raw.language = request.language;
		raw.region = request.region;
		fn(s_textCtx.load(), &raw);
		return true;
	}

	void TextClose()
	{
		bool notify;
		{
			std::lock_guard l(s_textMutex);
			notify = s_waiting;
			s_waiting = false;
			s_hasAnswer = false;
			s_answered = false;
		}
		wiiuc_text_fn fn = s_textFn.load();
		if (notify && fn)
			fn(s_textCtx.load(), nullptr);
	}

	bool TextAnswered()
	{
		return s_answered.load(std::memory_order_acquire);
	}

	bool TextTake(std::u16string& text, bool& cancelled)
	{
		if (!s_answered.load(std::memory_order_acquire))
			return false;
		std::lock_guard l(s_textMutex);
		if (!s_hasAnswer)
			return false;
		text = std::move(s_answer);
		s_answer.clear();
		cancelled = s_cancelled;
		s_hasAnswer = false;
		s_answered = false;
		return true;
	}
}

extern "C" __attribute__((visibility("default"))) void wiiuc_set_text_input(wiiuc_text_fn fn, void* ctx)
{
	std::lock_guard l(s_textMutex);
	s_textCtx = ctx;
	s_textFn = fn;
	if (!fn)
		s_waiting = false;
}

extern "C" __attribute__((visibility("default"))) int wiiuc_submit_text(const char* text)
{
	std::lock_guard l(s_textMutex);
	if (!s_waiting)
		return WIIUC_E_STATE;
	s_waiting = false;
	s_cancelled = text == nullptr;
	s_answer = text ? ToUTF16(text) : std::u16string();
	s_hasAnswer = true;
	s_answered.store(true, std::memory_order_release);
	return 0;
}
