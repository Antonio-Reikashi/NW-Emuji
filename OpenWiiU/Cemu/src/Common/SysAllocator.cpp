#include "SysAllocator.h"

void SysAllocatorContainer::Initialize()
{
	for (SysAllocatorBase* sysAlloc : m_sysAllocList)
	{
		sysAlloc->Initialize();
	}
}

uint64 SysAllocatorContainer::LayoutHash() const
{
	uint64 h = 0xcbf29ce484222325ull;
	for (const SysAllocatorBase* sysAlloc : m_sysAllocList)
		h = (h ^ sysAlloc->Layout()) * 0x100000001b3ull;
	return h;
}

void SysAllocatorContainer::PushSysAllocator(SysAllocatorBase* base)
{
	m_sysAllocList.push_back(base);
}

SysAllocatorContainer& SysAllocatorContainer::GetInstance()
{
	static SysAllocatorContainer s_instance;
	return s_instance;
}

SysAllocatorBase::SysAllocatorBase()
{
	SysAllocatorContainer::GetInstance().PushSysAllocator(this);
}