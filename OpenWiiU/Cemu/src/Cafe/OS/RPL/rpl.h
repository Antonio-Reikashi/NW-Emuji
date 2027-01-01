#pragma once

struct RPLModule;

#define RPL_INVALID_HANDLE		0xFFFFFFFF

void RPLLoader_InitState();
void RPLLoader_UnloadAll();

uint8* RPLLoader_AllocateTrampolineCodeSpace(sint32 size);

MPTR RPLLoader_AllocateCodeSpace(uint32 size, uint32 alignment);

uint32 RPLLoader_GetMaxCodeOffset();
uint32 RPLLoader_GetDataAllocatorAddr();

RPLModule* RPLLoader_LoadFromMemory(uint8* rplData, sint32 size, std::string_view name);
uint32 rpl_mapHLEImport(RPLModule* rplLoaderContext, const char* rplName, const char* funcName, bool functionMustExist);
void RPLLoader_Link();

MPTR RPLLoader_FindRPLExport(RPLModule* rplLoaderContext, const char* symbolName, bool isData);
uint32 RPLLoader_GetModuleEntrypoint(RPLModule* rplLoaderContext);

void RPLLoader_SetMainModule(RPLModule* rplLoaderContext);
uint32 RPLLoader_GetMainModuleHandle();

void RPLLoader_CallEntrypoints();
void RPLLoader_CallCoreinitEntrypoint();
void RPLLoader_NotifyControlPassedToApplication();

void RPLLoader_AddDependency(std::string_view name, bool isMainExecutable = false);
void RPLLoader_RemoveDependency(uint32 handle);
bool RPLLoader_HasDependency(std::string_view name);
void RPLLoader_UpdateDependencies();

void RPLLoader_LoadCoreinit();

uint32 RPLLoader_GetHandleByModuleName(const char* name);
const std::string RPLLoader_GetModuleNameByHandle(uint32 handle);
uint32 RPLLoader_GetMaxTLSModuleIndex();
bool RPLLoader_GetTLSDataByTLSIndex(sint16 tlsModuleIndex, uint8** tlsData, sint32* tlsSize);

uint32 RPLLoader_FindModuleOrHLEExport(uint32 moduleHandle, bool isData, const char* exportName);

uint32 RPLLoader_GetSDA1Base();
uint32 RPLLoader_GetSDA2Base();

std::span<RPLModule*> RPLLoader_GetModuleList();
RPLModule* RPLLoader_GetModuleByName(std::string_view name);

MEMPTR<void> RPLLoader_AllocateCodeCaveMem(uint32 alignment, uint32 size);
void RPLLoader_ReleaseCodeCaveMem(MEMPTR<void> addr);

// exports

#include "Cafe/OS/RPL/callable_sites.h"

// elf loader

uint32 ELF_LoadFromMemory(uint8* elfData, sint32 size, const char* name);
#ifdef NW_WIIU_HOST
#include "util/ChunkedHeap/ChunkedHeap.h"
struct RPLStateData
{
	struct Dependency
	{
		std::string name;
		uint32 flags;
		uint32 textBase;
		sint32 referenceCount;
		uint32 coreinitHandle;
		sint32 tlsModuleIndex;
	};
	struct Module
	{
		std::string name;
		uint32 textBase;
		uint32 dataBase;
		uint32 entrypointCalled;
		uint32 funcAlloc;
		uint32 funcFree;
	};
	struct Callable
	{
		uint64 fnOffset;
		uint32 address;
		uint32 pad;
	};
	struct Import
	{
		uint64 hash1;
		uint64 hash2;
		uint32 address;
		uint32 pad;
	};
	std::vector<Dependency> dependencies;
	std::vector<Module> modules;
	std::vector<Callable> callables;
	std::vector<Import> imports;
	std::vector<VHeap::NWRange> workarea, trampolineArea, codeArea;
	std::vector<uint32> trampolineBlocks;
	uint32 trampolineCurrent;
	uint32 trampolineOffset;
	uint32 counters[8];
};
PPCCallableFn RPLLoader_FindCallable(uint64 id);
bool RPLLoader_CallableIdsUnique();
void RPLLoader_StatesSave(RPLStateData& out, uintptr_t imageBase);
bool RPLLoader_StatesCompatible(const RPLStateData& in, std::string& why);
bool RPLLoader_StatesRestore(const RPLStateData& in, uintptr_t imageBase, std::string& why);
#endif
