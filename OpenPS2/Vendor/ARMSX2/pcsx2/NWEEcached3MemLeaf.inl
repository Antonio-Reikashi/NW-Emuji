// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+
#if !(defined(NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) && NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) || !(defined(NW_NOJIT_EE_CACHED3_MEM2) && NW_NOJIT_EE_CACHED3_MEM2)
#error "Memory leaf parts require BRANCH_RECORDS and MEM2"
#endif

	namespace MemLeaf
	{
		enum class Kind : u8 { Gpr, Fpu, Vu };
		template <u32 major>
		struct Leaf
		{
			static constexpr Kind kind = (major == 0x31 || major == 0x39) ? Kind::Fpu :
				(major == 0x36 || major == 0x3e) ? Kind::Vu : Kind::Gpr;
			static constexpr bool store = major == 0x2b || major == 0x3f || major == 0x1f || major == 0x28 ||
				major == 0x29 || major == 0x39 || major == 0x3e;
			static constexpr u32 width = (major == 0x1e || major == 0x1f || major == 0x36 || major == 0x3e) ? 16 :
				(major == 0x37 || major == 0x3f) ? 8 :
				(major == 0x20 || major == 0x24 || major == 0x28) ? 1 :
				(major == 0x21 || major == 0x25 || major == 0x29) ? 2 : 4;
			static constexpr bool counter = major == 0x23 || major == 0x20 || major == 0x24 || major == 0x21 || major == 0x25;

			static __fi u32 Address(u32 base, const Record* r)
			{
				u32 addr = base + s32(s16(r->imm));
				if constexpr (kind == Kind::Gpr && width == 16)
					addr &= ~15u;
				return addr;
			}
			static __fi bool Direct(u32 addr)
			{
				if constexpr (kind == Kind::Vu)
					return true;
				else if constexpr (kind == Kind::Gpr && width == 16)
					return true;
				else
				{
					if (addr & (width - 1))
						return false;
					if constexpr (counter)
						if ((addr & 0xffffe000u) == 0x10000000u)
							return false;
					return true;
				}
			}
			static __fi void Access(const Record* r, void* ptr)
			{
				if constexpr (kind == Kind::Vu)
				{
					if constexpr (store)
						std::memcpy(ptr, VU0.VF[r->rt].UL, 16);
					else
						std::memcpy(VU0.VF[r->rt].UL, ptr, 16);
				}
				else if constexpr (kind == Kind::Fpu)
				{
					if constexpr (store)
					{
						const u32 bits = fpuRegs.fpr[r->rt].Word();
						std::memcpy(ptr, &bits, 4);
					}
					else
					{
						u32 bits;
						std::memcpy(&bits, ptr, 4);
						fpuRegs.fpr[r->rt].SetWord(bits);
					}
				}
				else if constexpr (store && width < 16)
				{
					const u64 value = Gpr(r->gt).UD[0];
					std::memcpy(ptr, &value, width);
				}
				else if constexpr (store)
					std::memcpy(ptr, &cpuRegs.GPR.r[r->rt], width);
				else if constexpr (width <= 4)
				{
					using Value = std::conditional_t<width == 1, u8, std::conditional_t<width == 2, u16, u32>>;
					Value value;
					std::memcpy(&value, ptr, width);
					if constexpr (major == 0x24 || major == 0x25 || major == 0x27)
						Gpr(r->gt).UD[0] = value;
					else
						Gpr(r->gt).SD[0] = static_cast<std::make_signed_t<Value>>(value);
				}
				else if constexpr (width == 8)
				{
					u64 value;
					std::memcpy(&value, ptr, 8);
					Gpr(r->gt).UD[0] = value;
				}
				else
					std::memcpy(&cpuRegs.GPR.r[r->rt], ptr, width);
			}
		};

		template <u32 major, bool sp>
		static constexpr Handler Single()
		{
#if defined(NW_NOJIT_EE_CACHED3_SP_BASE) && NW_NOJIT_EE_CACHED3_SP_BASE
			if constexpr (Leaf<major>::kind == Kind::Fpu)
				return FpuMemory<Leaf<major>::store, sp>;
			else if constexpr (Leaf<major>::kind == Kind::Vu)
				return VuMemory<Leaf<major>::store, false, sp>;
			else
				return Memory<major, false, sp>;
#else
			if constexpr (Leaf<major>::kind == Kind::Fpu)
				return FpuMemory<Leaf<major>::store>;
			else if constexpr (Leaf<major>::kind == Kind::Vu)
				return VuMemory<Leaf<major>::store, false>;
			else
				return Memory<major>;
#endif
		}
	}

	template <bool sp>
	static Handler SingleMemory(u32 major)
	{
		switch (major)
		{
			case 0x23: return MemLeaf::Single<0x23, sp>();
			case 0x37: return MemLeaf::Single<0x37, sp>();
			case 0x2b: return MemLeaf::Single<0x2b, sp>();
			case 0x3f: return MemLeaf::Single<0x3f, sp>();
			case 0x1e: return MemLeaf::Single<0x1e, sp>();
			case 0x1f: return MemLeaf::Single<0x1f, sp>();
			case 0x31: return MemLeaf::Single<0x31, sp>();
			case 0x39: return MemLeaf::Single<0x39, sp>();
			case 0x36: return MemLeaf::Single<0x36, sp>();
			case 0x3e: return MemLeaf::Single<0x3e, sp>();
			case 0x21: return MemLeaf::Single<0x21, sp>();
			case 0x25: return MemLeaf::Single<0x25, sp>();
			case 0x28: return MemLeaf::Single<0x28, sp>();
			case 0x29: return MemLeaf::Single<0x29, sp>();
			case 0x20: return MemLeaf::Single<0x20, sp>();
			case 0x24: return MemLeaf::Single<0x24, sp>();
			case 0x27: return MemLeaf::Single<0x27, sp>();
			default: return nullptr;
		}
	}

