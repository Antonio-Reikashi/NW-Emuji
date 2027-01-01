// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <new>
#include <vector>
#include <sys/mman.h>

namespace NWVU1HotArena
{
	class Region
	{
	public:
		explicit constexpr Region(std::size_t capacity) : m_capacity(capacity) {}

		void* Take(std::size_t bytes)
		{
			const std::size_t size = Round(bytes);
			const std::size_t slot = size / Grain;
			if (slot < m_free.size() && !m_free[slot].empty())
			{
				void* p = m_free[slot].back();
				m_free[slot].pop_back();
				return p;
			}
			if (!m_base && !m_failed)
			{
				void* p = mmap(nullptr, m_capacity, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
				if (p == MAP_FAILED)
					m_failed = true;
				else
					m_base = static_cast<std::uint8_t*>(p);
			}
			if (!m_base || size > m_capacity - m_used)
				return nullptr;
			void* p = m_base + m_used;
			m_used += size;
			return p;
		}

		bool Give(void* p, std::size_t bytes)
		{
			const auto a = reinterpret_cast<std::uintptr_t>(p), b = reinterpret_cast<std::uintptr_t>(m_base);
			if (!m_base || a < b || a >= b + m_capacity)
				return false;
			const std::size_t slot = Round(bytes) / Grain;
			if (m_free.size() <= slot)
				m_free.resize(slot + 1);
			m_free[slot].push_back(p);
			return true;
		}

		void Release()
		{
			if (m_base)
				munmap(m_base, m_capacity);
			m_base = nullptr;
			m_used = 0;
			m_failed = false;
			std::vector<std::vector<void*>>().swap(m_free);
		}

	private:
		static constexpr std::size_t Grain = 64;
		static constexpr std::size_t Round(std::size_t bytes) { return (bytes + Grain - 1) & ~(Grain - 1); }
		std::size_t m_capacity;
		std::uint8_t* m_base = nullptr;
		std::size_t m_used = 0;
		bool m_failed = false;
		std::vector<std::vector<void*>> m_free;
	};

	inline Region g_records{96u << 20}, g_kick{96u << 20}, g_streams{32u << 20};
	inline Region* g_packing = nullptr;

	template <class T>
	struct Allocator
	{
		using value_type = T;
		Allocator() = default;
		template <class U>
		Allocator(const Allocator<U>&) {}
		T* allocate(std::size_t n)
		{
			if (g_packing)
				if (void* p = g_packing->Take(n * sizeof(T)))
					return static_cast<T*>(p);
			return static_cast<T*>(::operator new(n * sizeof(T)));
		}
		void deallocate(T* p, std::size_t n)
		{
			if (!g_records.Give(p, n * sizeof(T)) && !g_kick.Give(p, n * sizeof(T)))
				::operator delete(p);
		}
		template <class U>
		bool operator==(const Allocator<U>&) const { return true; }
	};

	template <class Vector>
	inline void Pack(Vector& v, Region& region)
	{
		if (v.empty())
			return;
		g_packing = &region;
		Vector packed(v.begin(), v.end());
		g_packing = nullptr;
		v.swap(packed);
	}
}

#include <array>
#include <memory>
namespace NWVU1HotArena
{
	template <class T, std::size_t N>
	class ColdArray
	{
	public:
		using Array = std::array<T, N>;
		ColdArray() = default;
		ColdArray(const ColdArray& o) : m_array(o.m_array ? std::make_unique<Array>(*o.m_array) : nullptr) {}
		ColdArray& operator=(const ColdArray& o)
		{
			if (this != &o)
			{
				if (!o.m_array)
					m_array.reset();
				else
					Make() = *o.m_array;
			}
			return *this;
		}
		Array& Make()
		{
			if (!m_array)
				m_array = std::make_unique<Array>();
			return *m_array;
		}
		T& operator[](std::size_t i) { return Make()[i]; }
		const T& operator[](std::size_t i) const { return (*m_array)[i]; }
		T* data() { return Make().data(); }
		const T* data() const { return m_array ? m_array->data() : nullptr; }
		static constexpr std::size_t size() { return N; }
		operator Array&() { return Make(); }
		operator const Array&() const { return *m_array; }

	private:
		std::unique_ptr<Array> m_array;
	};
}
