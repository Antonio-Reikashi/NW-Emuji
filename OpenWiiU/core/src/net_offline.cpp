// SPDX-License-Identifier: MPL-2.0
#include "Common/precompiled.h"
#include "Cafe/OS/common/OSCommon.h"
#include "Cafe/OS/RPL/COSModule.h"

namespace
{
	constexpr sint32 kNetworkDown = 0x2B;
	std::atomic<sint32> s_lastError{0};

	void Fail(PPCInterpreter_t* hCPU)
	{
		s_lastError = kNetworkDown;
		osLib_returnFromFunction(hCPU, -1);
	}
	void Ok(PPCInterpreter_t* hCPU) { osLib_returnFromFunction(hCPU, 0); }
	void Null(PPCInterpreter_t* hCPU) { osLib_returnFromFunction(hCPU, MPTR_NULL); }
	void LastError(PPCInterpreter_t* hCPU) { osLib_returnFromFunction(hCPU, s_lastError.load()); }
	void Same(PPCInterpreter_t* hCPU) { osLib_returnFromFunction(hCPU, hCPU->gpr[3]); }

	bool ParseDotted(const char* s, uint32& out)
	{
		uint32 parts[4], n = 0;
		while (n < 4)
		{
			if (*s < '0' || *s > '9')
				return false;
			uint32 v = 0;
			while (*s >= '0' && *s <= '9')
				v = v * 10 + (uint32)(*s++ - '0');
			if (v > 255)
				return false;
			parts[n++] = v;
			if (*s == '.' && n < 4)
				s++;
			else
				break;
		}
		if (n != 4 || *s != '\0')
			return false;
		out = (parts[0] << 24) | (parts[1] << 16) | (parts[2] << 8) | parts[3];
		return true;
	}

	void InetAton(PPCInterpreter_t* hCPU)
	{
		ppcDefineParamStr(text, 0);
		ppcDefineParamPtr(addr, uint32be, 1);
		uint32 v;
		if (!text || !ParseDotted(text, v))
		{
			osLib_returnFromFunction(hCPU, 0);
			return;
		}
		if (addr)
			*addr = v;
		osLib_returnFromFunction(hCPU, 1);
	}

	void InetPton(PPCInterpreter_t* hCPU)
	{
		ppcDefineParamS32(af, 0);
		ppcDefineParamStr(text, 1);
		ppcDefineParamPtr(addr, uint32be, 2);
		uint32 v;
		if (af != 2 || !text || !ParseDotted(text, v))
		{
			osLib_returnFromFunction(hCPU, 0);
			return;
		}
		if (addr)
			*addr = v;
		osLib_returnFromFunction(hCPU, 1);
	}

	MPTR s_ntoaBuffer = MPTR_NULL;
	void InetNtoa(PPCInterpreter_t* hCPU)
	{
		uint32 v = hCPU->gpr[3];
		if (s_ntoaBuffer == MPTR_NULL)
			s_ntoaBuffer = coreinit_allocFromSysArea(32, 4);
		char* out = (char*)memory_getPointerFromVirtualOffset(s_ntoaBuffer);
		snprintf(out, 32, "%u.%u.%u.%u", (v >> 24) & 0xFF, (v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
		osLib_returnFromFunction(hCPU, s_ntoaBuffer);
	}

	void InetNtop(PPCInterpreter_t* hCPU)
	{
		ppcDefineParamS32(af, 0);
		ppcDefineParamPtr(src, uint8, 1);
		ppcDefineParamPtr(dst, char, 2);
		ppcDefineParamU32(size, 3);
		if (af != 2 || !src || !dst)
		{
			osLib_returnFromFunction(hCPU, MPTR_NULL);
			return;
		}
		char text[16];
		int n = snprintf(text, sizeof(text), "%u.%u.%u.%u", src[0], src[1], src[2], src[3]);
		if ((uint32)n + 1 > size)
		{
			osLib_returnFromFunction(hCPU, MPTR_NULL);
			return;
		}
		memcpy(dst, text, n + 1);
		osLib_returnFromFunction(hCPU, hCPU->gpr[5]);
	}

	class OfflineSocketLibrary : public COSModule
	{
	public:
		std::string_view GetName() override { return "nsysnet"; }

		void RPLMapped() override
		{
			for (const char* name : {"socket_lib_init", "socket_lib_finish", "socketclose", "shutdown"})
				osLib_addFunction("nsysnet", name, Ok);
			for (const char* name : {"socket", "mw_socket", "setsockopt", "getsockopt", "bind", "listen", "accept", "connect",
					 "send", "recv", "select", "getsockname", "getpeername", "getaddrinfo", "recvfrom", "recvfrom_ex",
					 "sendto", "sendto_multi", "sendto_multi_ex", "NSSLCreateContext", "NSSLSetClientPKI", "NSSLAddServerPKI",
					 "NSSLAddServerPKIExternal", "NSSLAddServerPKIGroups", "NSSLDestroyContext",
					 "NSSLExportInternalServerCertificate", "NSSLExportInternalClientCertificate"})
				osLib_addFunction("nsysnet", name, Fail);
			for (const char* name : {"gethostbyname", "gethostbyaddr"})
				osLib_addFunction("nsysnet", name, Null);
			for (const char* name : {"htons", "htonl", "ntohs", "ntohl"})
				osLib_addFunction("nsysnet", name, Same);
			osLib_addFunction("nsysnet", "socketlasterr", LastError);
			osLib_addFunction("nsysnet", "inet_aton", InetAton);
			osLib_addFunction("nsysnet", "inet_pton", InetPton);
			osLib_addFunction("nsysnet", "inet_ntoa", InetNtoa);
			osLib_addFunction("nsysnet", "inet_ntop", InetNtop);
		}
	};
}

namespace nsysnet
{
	COSModule* GetModule()
	{
		static OfflineSocketLibrary s_module;
		return &s_module;
	}
}
