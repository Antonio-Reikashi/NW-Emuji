#if defined(NW_IR_PAIRS_HANDLERS)
		IR_FUSED(IROp::FCmp, IROp::FpCondToReg)
		{
			switch (inst->dest) {
			case IRFpCompareMode::False:
				mips->fpcond = 0;
				break;
			case IRFpCompareMode::EitherUnordered:
			{
				float a = mips->f[inst->src1];
				float b = mips->f[inst->src2];
				mips->fpcond = !(a > b || a < b || a == b);
				break;
			}
			case IRFpCompareMode::EqualOrdered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2];
				break;
			case IRFpCompareMode::EqualUnordered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2] || my_isnan(mips->f[inst->src1]) || my_isnan(mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessEqualOrdered:
				mips->fpcond = mips->f[inst->src1] <= mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessEqualUnordered:
				mips->fpcond = !(mips->f[inst->src1] > mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessOrdered:
				mips->fpcond = mips->f[inst->src1] < mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessUnordered:
				mips->fpcond = !(mips->f[inst->src1] >= mips->f[inst->src2]);
				break;
			}
			inst++;
		}
		{
			mips->r[inst->dest] = mips->fpcond;
			IR_NEXT;
		}
		IR_FUSED(IROp::LoadVec4, IROp::LoadVec4)
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy(&mips->f[inst->dest], space.GetPointerUnchecked(base), 4 * 4);
			inst++;
		}
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy(&mips->f[inst->dest], space.GetPointerUnchecked(base), 4 * 4);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWDcExitIfNeq, IROp::NWG_Load32_Exit)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		}
		IR_FUSED(IROp::ShlImm, IROp::Or)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::AddConst)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Downcount, IROp::AndConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::NWDcSetConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::ExitToConstIfNeq)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Vec4VfpuMultiDot, IROp::NWG_FMov_FMov_FMov_FMov)
		{
			vfpu_multi_dot(&mips->f[inst->dest], &mips->f[inst->src1], &mips->f[inst->src2], IRMULTIDOT_TERMS(inst->constant), (inst->constant & IRMULTIDOT_TRANSPOSED) != 0);
			if (const u32 skip = IRMULTIDOT_SKIP(inst->constant)) {
				for (int i = 0; i < 4; i++) {
					if (skip & (1 << i))
						mips->f[inst->dest + i] = 0.0f;
				}
			}
			inst++;
		}
		{
		{
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::OptAddConst, IROp::OptAddConst)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcSetConst, IROp::ExitToConstIfNeq)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcSetConst, IROp::ExitToReg)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::AddConst, IROp::Store32)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::StoreVec4, IROp::StoreVec4)
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy((float *)space.GetPointerUnchecked(base), &mips->f[inst->dest], 4 * 4);
			inst++;
		}
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy((float *)space.GetPointerUnchecked(base), &mips->f[inst->dest], 4 * 4);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::OptAddConst, IROp::ExitToConst)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::NWDcSetConstx2, IROp::ExitToConstIfEq)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::AddConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::NWJrRa)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::ShrImm, IROp::AndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_FMov_FMov_FMov_FMov, IROp::Vec4VfpuMultiDot)
		{
		{
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
		}
		}
		{
			vfpu_multi_dot(&mips->f[inst->dest], &mips->f[inst->src1], &mips->f[inst->src2], IRMULTIDOT_TERMS(inst->constant), (inst->constant & IRMULTIDOT_TRANSPOSED) != 0);
			if (const u32 skip = IRMULTIDOT_SKIP(inst->constant)) {
				for (int i = 0; i < 4; i++) {
					if (skip & (1 << i))
						mips->f[inst->dest + i] = 0.0f;
				}
			}
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32)
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Mov, IROp::NWSetConstExit)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::NWStoreFloatx2, IROp::NWStoreFloatx2)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::NWStore32x2)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Mult, IROp::MfLo)
		{
		{
			s64 result = (s64)(s32)mips->r[inst->src1] * (s64)(s32)mips->r[inst->src2];
			memcpy(&mips->lo, &result, 8);
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->lo;
			IR_NEXT;
		}
		IR_FUSED(IROp::Store16, IROp::Store16)
		{
			space.WriteUnchecked_U16(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U16(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Or, IROp::ShrImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::ShrImm, IROp::OptAndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::OrConst, IROp::OrConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_OptAddConst_Store32, IROp::NWStore32x2)
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::NWG_Dc_SetConst_Exit)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		}
		IR_FUSED(IROp::LoadFloat, IROp::StoreFloat)
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Slt, IROp::OptAddConst)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::ShrImm, IROp::Or)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcExitIfEq, IROp::Mov)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_FMov_FMov_FMov_FMov, IROp::NWG_FMov_FMov_FMov_FMov)
		{
		{
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
		}
		}
		{
		{
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::ShrImm, IROp::ShlImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWMovx2, IROp::NWMovx2)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::AndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::SetConst, IROp::ExitToReg)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::ShrImm, IROp::OptOrConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] |= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Downcount, IROp::AddConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::SetConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::NWDcExitIfNeq)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfNeq, IROp::Mov)
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::AddConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::StoreFloat, IROp::LoadFloat)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Add, IROp::Add)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_ExitIfNeq_Load32, IROp::ExitToConst)
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::Mov)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32AddConst)
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::AddConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::Load32)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Downcount, IROp::ExitToConstIfLeZ)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			if ((s32)mips->r[inst->src1] <= 0)
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::SetConst, IROp::SltU)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::Mov)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::ShlImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstStore32, IROp::NWSetConstStore32)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::NWDcSetConstx2)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfNeq, IROp::OptAddConst)
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Downcount, IROp::ShlImm)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::NWG_ExitIfNeq_Load32)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWG_Dc_Load32_Load32, IROp::NWLoad32x2)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Or, IROp::ShlImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::ExitToConst)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::NWG_Store32_OptAddConst, IROp::NWG_OptAddConst_Store32)
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Store8, IROp::Store8)
		{
			space.WriteUnchecked_U8(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U8(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::AndConst)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWLoad32x3, IROp::OptAddConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Downcount, IROp::Load16)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Downcount, IROp::Load8)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStore32x3, IROp::Store32)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::AndConst)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::Slt)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::Load16Ext)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::Mov)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::ShrImm, IROp::ShrImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::Load16Ext, IROp::Store32)
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Store16, IROp::OptAddConst)
		{
			space.WriteUnchecked_U16(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::NWDcExitIfEq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::OrConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::Store32)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::FNeg, IROp::FNeg)
		{
			mips->f[inst->dest] = -mips->f[inst->src1];
			inst++;
		}
		{
			mips->f[inst->dest] = -mips->f[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32x2)
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Downcount, IROp::SltConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfEq, IROp::Load8)
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Or, IROp::Or)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::OptOrConst, IROp::NWStore32Load32)
		{
			mips->r[inst->dest] |= inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWLoad32AddConst, IROp::NWJrRa)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::Add, IROp::Load8)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfEq, IROp::NWDcSetConstx2)
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstExitIfEq, IROp::Load32)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load8, IROp::ExitToConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::ShlImm, IROp::OptAddConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcExitIfEq, IROp::Load32)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load8, IROp::Load8)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstx2, IROp::NWSetConstExit)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::Load32, IROp::AndConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Dc_SetConst_ExitIfEq, IROp::Load32)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::OptAddConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::NWDcExitIfEq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::SltConst, IROp::OptAddConst)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::NWDcExitIfNeq)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStore32Load32, IROp::ShrImm)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::ShlImm)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::FAdd, IROp::FAdd)
		{
			mips->f[inst->dest] = mips->f[inst->src1] + mips->f[inst->src2];
			inst++;
		}
		{
			mips->f[inst->dest] = mips->f[inst->src1] + mips->f[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Slt, IROp::Store32)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::ShrImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::NWDcExitIfEq)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStore32x3, IROp::NWStore32x3)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::NWMovx2)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::And, IROp::Add)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Downcount, IROp::ShrImm)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Dc_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWStore32x2, IROp::Load32)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::OrConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::NWDcExitIfEq)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWMovx2, IROp::Mov)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_ExitIfNeq_Load32, IROp::Load32)
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::NWStore32x3)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::ShrImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::Load32)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfEq, IROp::Store32)
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_ExitIfEq_Load32, IROp::ExitToConst)
		{
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::NWDcExitIfEq, IROp::NWG_Load32_Exit)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		}
		IR_FUSED(IROp::NWDcExitIfNeq, IROp::Mov)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstx2, IROp::NWSetConstExitIfEq)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::And)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStore32x2, IROp::ExitToConstIfNeq)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStore32Load32, IROp::NWStore32Load32)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::FMovFromGPR, IROp::FCvtSW)
		{
			memcpy(&mips->f[inst->dest], &mips->r[inst->src1], 4);
			inst++;
		}
		{
			mips->f[inst->dest] = (float)mips->fs[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::FSub, IROp::FSub)
		{
			mips->f[inst->dest] = mips->f[inst->src1] - mips->f[inst->src2];
			inst++;
		}
		{
			mips->f[inst->dest] = mips->f[inst->src1] - mips->f[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::NWG_OptAddConst_AndConst_ExitToReg)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			}
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		}
		IR_FUSED(IROp::Load32, IROp::Add)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::ShlImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWLoad32x2, IROp::NWG_Store32_OptAddConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWDcMov, IROp::Mov)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::Sub, IROp::Sub)
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcExitIfEq, IROp::AndConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Dc_OptAddConst_Store32, IROp::NWG_Mov_Store32)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWG_Load32_Load32_Load32_Load32, IROp::OptAddConst)
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWLoad32AddConst, IROp::NWAndConstExitToReg)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::ExitToConstIfNeq, IROp::Sub)
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcExitIfNeq, IROp::Load32)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfNeq, IROp::Load8)
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::OptAddConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWLoad32x2, IROp::OptAddConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::NWStoreFloatx2)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::SltU, IROp::NWDcExitIfEq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::NWSetConstx2)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::StoreFloat, IROp::OptAddConst)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::OptAndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Downcount, IROp::NWAndConstExitToReg)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::Or, IROp::OptAddConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcSetConstx2, IROp::NWSetConstx2)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcMov, IROp::NWSetConstExit)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::NWStoreFloatx2, IROp::StoreFloat)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load16Ext, IROp::OptAddConst)
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::Sub)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoadFloat, IROp::LoadFloat)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::OptAndConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Downcount, IROp::Store32)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Downcount, IROp::ExitToConstIfLtZ)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			if ((s32)mips->r[inst->src1] < 0)
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::Add)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::SltU, IROp::NWDcExit)
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::OrConst, IROp::ShlImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::SltConst, IROp::ExitToConstIfEq)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OptOrConst, IROp::Store32)
		{
			mips->r[inst->dest] |= inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_LoadFloat_LoadFloat_LoadFloat, IROp::NWG_LoadFloat_LoadFloat_LoadFloat)
		{
		{
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::ShlImm, IROp::ShrImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Store32_Mov, IROp::NWG_Store32_Mov)
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
		}
		}
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Load32, IROp::NWG_ShlImm_Add_Load32)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWMovx2, IROp::NWDcExitIfEq)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::SltU, IROp::Sub)
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAndConst, IROp::Or)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::NWAndConstExitToReg)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::NWG_Add_Store32, IROp::Slt)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::OrConst, IROp::NWSetConstx2)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Downcount, IROp::Load16Ext)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::AndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::SetConst, IROp::Slt)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::AddConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcExitIfEq, IROp::AddConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Add, IROp::OptAddConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoadFloat, IROp::FCmp)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			switch (inst->dest) {
			case IRFpCompareMode::False:
				mips->fpcond = 0;
				break;
			case IRFpCompareMode::EitherUnordered:
			{
				float a = mips->f[inst->src1];
				float b = mips->f[inst->src2];
				mips->fpcond = !(a > b || a < b || a == b);
				break;
			}
			case IRFpCompareMode::EqualOrdered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2];
				break;
			case IRFpCompareMode::EqualUnordered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2] || my_isnan(mips->f[inst->src1]) || my_isnan(mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessEqualOrdered:
				mips->fpcond = mips->f[inst->src1] <= mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessEqualUnordered:
				mips->fpcond = !(mips->f[inst->src1] > mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessOrdered:
				mips->fpcond = mips->f[inst->src1] < mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessUnordered:
				mips->fpcond = !(mips->f[inst->src1] >= mips->f[inst->src2]);
				break;
			}
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcSetConstx2, IROp::NWSetConstExit)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::SltConst, IROp::Downcount)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::And, IROp::AddConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfEq, IROp::OptAddConst)
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Sub, IROp::Add)
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::NWDcExitIfNeq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::NWSetConstExit)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::AddConst, IROp::NWSetConstx2)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::ExitToConstIfGtZ)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			if ((s32)mips->r[inst->src1] > 0)
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Store8, IROp::OptAddConst)
		{
			space.WriteUnchecked_U8(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::Load32)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcExitIfEq, IROp::NWMovx2)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::SltU, IROp::NWMovx2)
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::ExitToConstIfNeq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcExitIfEq, IROp::OptAddConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Downcount, IROp::FMov)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			mips->f[inst->dest] = mips->f[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAndConst, IROp::OptAndConst)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Downcount, IROp::Add)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::AddConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAndConst, IROp::ExitToConstIfNeq)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::LoadVec4)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy(&mips->f[inst->dest], space.GetPointerUnchecked(base), 4 * 4);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::AndConst, IROp::NWG_Dc_SetConst_ExitIfEq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWDcOptAddConst, IROp::ShlImm)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfLeZ, IROp::NWDcExitIfNeq)
		{
			if ((s32)mips->r[inst->src1] <= 0)
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStore32x2, IROp::Mov)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::Sub, IROp::SltU)
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstx2, IROp::ExitToConstIfNeq)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcMov, IROp::NWMovx2)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_ShlImm_Add, IROp::Load16Ext)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			IR_NEXT;
		}
		IR_FUSED(IROp::Add, IROp::ShrImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::NWJrRa)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::ExitToConstIfNeq, IROp::AndConst)
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::ExitToConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::ExitToConstIfNeq, IROp::NWDcExitIfEq)
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWLoad32x2, IROp::NWG_OptAddConst_AndConst_ExitToReg)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			}
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		}
		IR_FUSED(IROp::NWG_Dc_OptAddConst_Store32, IROp::Load32)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Store16, IROp::Load32)
		{
			space.WriteUnchecked_U16(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::LoadFloat, IROp::FCmp)
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			switch (inst->dest) {
			case IRFpCompareMode::False:
				mips->fpcond = 0;
				break;
			case IRFpCompareMode::EitherUnordered:
			{
				float a = mips->f[inst->src1];
				float b = mips->f[inst->src2];
				mips->fpcond = !(a > b || a < b || a == b);
				break;
			}
			case IRFpCompareMode::EqualOrdered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2];
				break;
			case IRFpCompareMode::EqualUnordered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2] || my_isnan(mips->f[inst->src1]) || my_isnan(mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessEqualOrdered:
				mips->fpcond = mips->f[inst->src1] <= mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessEqualUnordered:
				mips->fpcond = !(mips->f[inst->src1] > mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessOrdered:
				mips->fpcond = mips->f[inst->src1] < mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessUnordered:
				mips->fpcond = !(mips->f[inst->src1] >= mips->f[inst->src2]);
				break;
			}
			IR_NEXT;
		}
		IR_FUSED(IROp::Or, IROp::Mov)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::Or)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Dc_Load32_Load32, IROp::Mov)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::Load16, IROp::OptAndConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::AddConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32x3)
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load16Ext, IROp::NWG_ShlImm_Add)
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWDcOptAddConst, IROp::SltConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcExitIfNeq, IROp::AndConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_SetConst_SetConst_ExitIfEq, IROp::Mov)
		{
		{
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Mov_Store32, IROp::NWStore32x3)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::AndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStore32x3, IROp::NWDcExitIfNeq)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::MfLo, IROp::Add)
		{
			mips->r[inst->dest] = mips->lo;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::Store32)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcExitIfEq, IROp::ShlImm)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::Downcount, IROp::Load8Ext)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = SignExtend8ToU32(space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant));
			IR_NEXT;
		}
		IR_FUSED(IROp::And, IROp::Or)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::NWDcExitIfEq)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcExitIfNeq, IROp::ShrImm)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::NWG_ExitIfEq_Load32)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::Load8)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::Load32)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load16Ext, IROp::OptFCvtSWFromGPR)
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			inst++;
		}
		{
			mips->f[inst->dest] = (float)(int)mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcExitIfEq, IROp::SltU)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstExitIfEq, IROp::ShlImm)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::Load8, IROp::Store8)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U8(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Or, IROp::Store32)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Or, IROp::OptAndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStore32x3, IROp::NWStore32x2)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load16Ext, IROp::Load16Ext)
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			inst++;
		}
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::NWDcSetConstx2)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::Mov)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWMovx2, IROp::ShrImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::Or, IROp::SltU)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Sub, IROp::Or)
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Downcount, IROp::NWStore32x3)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWLoad32AddConst, IROp::NWG_Store32_OptAddConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Load32, IROp::Store16)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U16(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OrConst, IROp::ShrImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::OrConst, IROp::AndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::SltConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Not, IROp::And)
		{
			mips->r[inst->dest] = ~mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Add_Load32, IROp::Load32)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAndConst, IROp::ShrImm)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::Sub, IROp::Mult)
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
		{
			s64 result = (s64)(s32)mips->r[inst->src1] * (s64)(s32)mips->r[inst->src2];
			memcpy(&mips->lo, &result, 8);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Add, IROp::Mult)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
		{
			s64 result = (s64)(s32)mips->r[inst->src1] * (s64)(s32)mips->r[inst->src2];
			memcpy(&mips->lo, &result, 8);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWDcExitIfNeq, IROp::Load8)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_ExitIfNeq_Load32, IROp::NWLoad32x3)
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Load32_Load32_Load32_Load32, IROp::Load32)
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Add, IROp::SltConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::SltConst, IROp::Store32)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_ExitIfEq_Load32, IROp::NWG_Load32_Load32_Load32_Load32)
		{
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWStore32x2, IROp::NWDcExitIfEq)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::NWG_OptAddConst_AndConst_ExitToReg)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			}
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		}
		IR_FUSED(IROp::XorConst, IROp::ExitToConstIfEq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] ^ inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::SltU, IROp::XorConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] ^ inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::SltU)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::OptOrConst, IROp::NWG_Store32_OptAddConst)
		{
			mips->r[inst->dest] |= inst->constant;
			inst++;
		}
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::FMovToGPR, IROp::FMovToGPR)
		{
			memcpy(&mips->r[inst->dest], &mips->f[inst->src1], 4);
			inst++;
		}
		{
			memcpy(&mips->r[inst->dest], &mips->f[inst->src1], 4);
			IR_NEXT;
		}
		IR_FUSED(IROp::MfLo, IROp::SarImm)
		{
			mips->r[inst->dest] = mips->lo;
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::SarImm, IROp::Store16)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			space.WriteUnchecked_U16(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::NWSetConstx2)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstx2, IROp::NWG_ExitIfNeq_Load32)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Load8, IROp::NWG_ExitIfNeq_Load32)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Store32, IROp::OrConst)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::Mult)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
		{
			s64 result = (s64)(s32)mips->r[inst->src1] * (s64)(s32)mips->r[inst->src2];
			memcpy(&mips->lo, &result, 8);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::OptAddConst, IROp::ShlImm)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Dc_Load32_Load32, IROp::SltU)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::SltU, IROp::NWG_ExitIfNeq_Mov_Exit)
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		}
		IR_FUSED(IROp::ShrImm, IROp::Mov)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::ExitToConstIfEq)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::ExitToConstIfEq)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWMovx2, IROp::NWG_Dc_SetConst_Exit)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		}
		IR_FUSED(IROp::OptAddConst, IROp::NWG_Add_Store32)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Store32, IROp::NWG_SetConst_SetConst_ExitIfEq)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Load8, IROp::And)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstx2, IROp::ExitToReg)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::SetConstF, IROp::FCmp)
		{
			memcpy(&mips->f[inst->dest], &inst->constant, 4);
			inst++;
		}
		{
			switch (inst->dest) {
			case IRFpCompareMode::False:
				mips->fpcond = 0;
				break;
			case IRFpCompareMode::EitherUnordered:
			{
				float a = mips->f[inst->src1];
				float b = mips->f[inst->src2];
				mips->fpcond = !(a > b || a < b || a == b);
				break;
			}
			case IRFpCompareMode::EqualOrdered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2];
				break;
			case IRFpCompareMode::EqualUnordered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2] || my_isnan(mips->f[inst->src1]) || my_isnan(mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessEqualOrdered:
				mips->fpcond = mips->f[inst->src1] <= mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessEqualUnordered:
				mips->fpcond = !(mips->f[inst->src1] > mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessOrdered:
				mips->fpcond = mips->f[inst->src1] < mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessUnordered:
				mips->fpcond = !(mips->f[inst->src1] >= mips->f[inst->src2]);
				break;
			}
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::NWSetConstExit)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::Load16, IROp::OptAddConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::NWJrRa)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::NWDcSetConstx2, IROp::ExitToReg)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::FTrunc, IROp::FMovToGPR)
		{
			mips->fs[inst->dest] = SaturatedFloatToInt(truncf(FlushForConversion(mips, mips->f[inst->src1])));
			inst++;
		}
		{
			memcpy(&mips->r[inst->dest], &mips->f[inst->src1], 4);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcSetConstx2, IROp::ExitToConstIfNeq)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::Downcount)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Load8, IROp::AndConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfEq, IROp::ShlImm)
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcOptAddConst, IROp::OptAddConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::SltU)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::NWSetConstStore32)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_ExitIfNeq_Load32, IROp::NWG_Load32_Load32_Load32_Load32)
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::SetConst, IROp::Load32Right)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
		{
			u32 addr = mips->r[inst->src1] + inst->constant;
			u32 shift = (addr & 3) * 8;
			u32 mem = space.ReadUnchecked_U32(addr & 0xfffffffc);
			u32 destMask = 0xffffff00 << (24 - shift);
			mips->r[inst->dest] = (mips->r[inst->dest] & destMask) | (mem >> shift);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::OptAddConst, IROp::OptAndConst)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Load8, IROp::OptFCvtSWFromGPR)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->f[inst->dest] = (float)(int)mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfNeq, IROp::ShrImm)
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::Load16Ext, IROp::Load32)
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_ShlImm_Add, IROp::Add)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Store32_Mov, IROp::NWG_Mov_Store32)
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::NWSetConstExitIfEq)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::SltU, IROp::OptAndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::Load16Ext)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			IR_NEXT;
		}
		IR_FUSED(IROp::Downcount, IROp::OptAndConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWMovx2, IROp::NWSetConstExit)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::OptAndConst, IROp::SltU)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Add_Store32, IROp::Load32)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OrConst, IROp::AddConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::FpCondToReg, IROp::SetConst)
		{
			mips->r[inst->dest] = mips->fpcond;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstx2, IROp::NWSetConstx2)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Downcount, IROp::FCmp)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			switch (inst->dest) {
			case IRFpCompareMode::False:
				mips->fpcond = 0;
				break;
			case IRFpCompareMode::EitherUnordered:
			{
				float a = mips->f[inst->src1];
				float b = mips->f[inst->src2];
				mips->fpcond = !(a > b || a < b || a == b);
				break;
			}
			case IRFpCompareMode::EqualOrdered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2];
				break;
			case IRFpCompareMode::EqualUnordered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2] || my_isnan(mips->f[inst->src1]) || my_isnan(mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessEqualOrdered:
				mips->fpcond = mips->f[inst->src1] <= mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessEqualUnordered:
				mips->fpcond = !(mips->f[inst->src1] > mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessOrdered:
				mips->fpcond = mips->f[inst->src1] < mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessUnordered:
				mips->fpcond = !(mips->f[inst->src1] >= mips->f[inst->src2]);
				break;
			}
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::ShlImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::OptFCvtSWFromGPR, IROp::SetConstF)
		{
			mips->f[inst->dest] = (float)(int)mips->r[inst->src1];
			inst++;
		}
		{
			memcpy(&mips->f[inst->dest], &inst->constant, 4);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStoreFloatx2, IROp::NWG_Dc_SetConst_Exit)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		}
		IR_FUSED(IROp::ShrImm, IROp::OptAddConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Or, IROp::NWG_Dc_SetConst_ExitIfEq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWG_Store32_Mov, IROp::NWStore32x3)
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
		}
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAndConst, IROp::OptOrConst)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] |= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfNeq, IROp::Load16)
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Dc_Load32_Load32, IROp::NWLoad32AddConst)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Load16, IROp::OptFCvtSWFromGPR)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->f[inst->dest] = (float)(int)mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Store32_OptAddConst, IROp::Store32)
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
		}
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::NWG_ShlImm_Add)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Mov, IROp::NWG_Dc_SetConst_SetConst_Exit)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		}
		IR_FUSED(IROp::Downcount, IROp::ExitToConstIfGtZ)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			if ((s32)mips->r[inst->src1] > 0)
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load16, IROp::Mov)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::LoadFloat, IROp::FAdd)
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->f[inst->dest] = mips->f[inst->src1] + mips->f[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::NWG_Dc_SetConst_Exit)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		}
		IR_FUSED(IROp::NWSetConstx2, IROp::NWG_SetConst_SetConst_Exit)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		}
		IR_FUSED(IROp::NWG_FMov_FMov, IROp::FMov)
		{
		{
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
		}
		}
		{
			mips->f[inst->dest] = mips->f[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcOptAddConst, IROp::Slt)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Add, IROp::AddConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_FMov_FMov_FMov_FMov, IROp::StoreVec4)
		{
		{
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
		}
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy((float *)space.GetPointerUnchecked(base), &mips->f[inst->dest], 4 * 4);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::SltUConst, IROp::Mov)
		{
			mips->r[inst->dest] = mips->r[inst->src1] < inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::ExitToConstIfEq)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcOptAddConst, IROp::ExitToConstIfEq)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStore32x2, IROp::OptAddConst)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfLeZ, IROp::Load32)
		{
			if ((s32)mips->r[inst->src1] <= 0)
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_ShlImm_Add, IROp::ShlImm)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcExitIfNeq, IROp::AddConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstStore32, IROp::Mov)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::NWG_ExitIfNeq_Load32)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Load32, IROp::NWG_Add_Store32)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWSetConstx2, IROp::NWSetConstExitIfNeq)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcExitIfNeq, IROp::OptAddConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcExitIfEq, IROp::NWLoad32AddConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Downcount, IROp::Sub)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcExitIfNeq, IROp::NWG_Mov_Exit)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		}
		IR_FUSED(IROp::Add, IROp::SltU)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWLoad32x3, IROp::NWStore32x3)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstExitIfEq, IROp::Mov)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::SltUConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstx2, IROp::NWG_SetConst_SetConst_ExitIfEq)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Slt, IROp::NWG_Dc_SetConst_ExitIfEq)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			inst++;
		}
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::LoadFloat, IROp::OptAddConst)
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::LoadFloat)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::FRound, IROp::FRound)
		{
			mips->fs[inst->dest] = SaturatedFloatToInt(round_ieee_754(FlushForConversion(mips, mips->f[inst->src1])));
			inst++;
		}
		{
			mips->fs[inst->dest] = SaturatedFloatToInt(round_ieee_754(FlushForConversion(mips, mips->f[inst->src1])));
			IR_NEXT;
		}
		IR_FUSED(IROp::Add, IROp::NWDcExit)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::NWG_Dc_SetConst_ExitIfEq, IROp::ShrImm)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::SltU, IROp::ShlImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWMovx2, IROp::ExitToConstIfEq)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load8, IROp::OptAddConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Load16Ext, IROp::FMovFromGPR)
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			inst++;
		}
		{
			memcpy(&mips->f[inst->dest], &mips->r[inst->src1], 4);
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAndConst, IROp::Mov)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::AndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Or, IROp::AddConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::FAdd, IROp::StoreFloat)
		{
			mips->f[inst->dest] = mips->f[inst->src1] + mips->f[inst->src2];
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::FpCondToReg, IROp::LoadFloat)
		{
			mips->r[inst->dest] = mips->fpcond;
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::FpCondToReg, IROp::ExitToConstIfEq)
		{
			mips->r[inst->dest] = mips->fpcond;
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::LoadVec4, IROp::StoreVec4)
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy(&mips->f[inst->dest], space.GetPointerUnchecked(base), 4 * 4);
			inst++;
		}
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy((float *)space.GetPointerUnchecked(base), &mips->f[inst->dest], 4 * 4);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::LoadFloat, IROp::NWG_Load32_Load32_Load32_Load32)
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWG_OptAddConst_Store32, IROp::OptAddConst)
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Downcount, IROp::NWStoreFloatx2)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load8, IROp::AddConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstStore32, IROp::Store32)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAndConst, IROp::AndConst)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Not, IROp::OptAndConst)
		{
			mips->r[inst->dest] = ~mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::ShrImm, IROp::Add)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::SetConstF, IROp::SetConstF)
		{
			memcpy(&mips->f[inst->dest], &inst->constant, 4);
			inst++;
		}
		{
			memcpy(&mips->f[inst->dest], &inst->constant, 4);
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAndConst, IROp::ShlImm)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::Add)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::StoreFloat, IROp::NWAndConstExitToReg)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Store32_OptAddConst)
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Add, IROp::Mov)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::NWSetConstExit)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::Vec2Unpack16To32, IROp::Vec2Unpack16To32)
		{
		{
			const u32 dest = inst->dest;
			const u32 src1 = inst->src1;
			const u32 temp0 = (mips->fi[src1] << 16);
			const u32 temp1 = (mips->fi[src1] & 0xFFFF0000);
			mips->fi[dest] = temp0;
			mips->fi[dest + 1] = temp1;
			inst++;
		}
		}
		{
		{
			const u32 dest = inst->dest;
			const u32 src1 = inst->src1;
			const u32 temp0 = (mips->fi[src1] << 16);
			const u32 temp1 = (mips->fi[src1] & 0xFFFF0000);
			mips->fi[dest] = temp0;
			mips->fi[dest + 1] = temp1;
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWDcLoadFloat, IROp::NWG_LoadFloat_LoadFloat_LoadFloat)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWDcExitIfEq, IROp::NWG_Load32_Load32_Load32_Load32)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::FCvtSW, IROp::LoadFloat)
		{
			mips->f[inst->dest] = (float)mips->fs[inst->src1];
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::MfLo, IROp::NWG_ShlImm_Add_LoadFloat)
		{
			mips->r[inst->dest] = mips->lo;
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Load32, IROp::Or)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::And)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::NWG_Store32_Mov)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWLoad32AddConst, IROp::Store32)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Add, IROp::AndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::SltU, IROp::Add)
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::FNeg, IROp::Vec4Slt)
		{
			mips->f[inst->dest] = -mips->f[inst->src1];
			inst++;
		}
		{
		{
			float result[4];
			for (int i = 0; i < 4; i++)
				result[i] = mips->f[inst->src1 + i] < mips->f[inst->src2 + i] ? 1.0f : 0.0f;
			memcpy(&mips->f[inst->dest], result, sizeof(result));
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::OptAddConst, IROp::StoreFloat)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Vec4Init, IROp::Vec4Blend)
		{
		{
			memcpy(&mips->f[inst->dest], vec4InitValues[inst->src1], 4 * sizeof(float));
			inst++;
		}
		}
		{
		{
			const u32 dest = inst->dest;
			const u32 src1 = inst->src1;
			const u32 src2 = inst->src2;
			const u32 constant = inst->constant;
			float temp[4];
			for (u32 i = 0; i < 4; i++)
				temp[i] = ((constant >> i) & 1) ? mips->f[src2 + i] : mips->f[src1 + i];
			for (u32 i = 0; i < 4; i++)
				mips->f[dest + i] = temp[i];
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Downcount, IROp::ExitToPC)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			IR_EXIT(mips->pc);
		}
		IR_FUSED(IROp::ShlImm, IROp::SetConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::FNeg, IROp::NWG_FMov_FMov)
		{
			mips->f[inst->dest] = -mips->f[inst->src1];
			inst++;
		}
		{
		{
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::SetConstF, IROp::FAdd)
		{
			memcpy(&mips->f[inst->dest], &inst->constant, 4);
			inst++;
		}
		{
			mips->f[inst->dest] = mips->f[inst->src1] + mips->f[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWLoadFloatx2, IROp::OptAddConst)
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStore32x2, IROp::NWDcExitIfNeq)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Add, IROp::Store16)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
			space.WriteUnchecked_U16(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::SltConst)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWLoad32AddConst, IROp::AndConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::LoadFloat, IROp::ExitToConst)
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::ExitToConstIfNeq, IROp::Or)
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStore32x3, IROp::NWSetConstStore32)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::NWDcExitIfNeq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OrConst, IROp::NWStore32x3)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstStore32, IROp::NWDcExitIfNeq)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Add, IROp::NWMovx2)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::StoreFloat, IROp::FMov)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->f[inst->dest] = mips->f[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Store32_OptAddConst, IROp::OptAddConst)
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Downcount, IROp::Vec4VfpuMultiDot)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
		}
		{
			vfpu_multi_dot(&mips->f[inst->dest], &mips->f[inst->src1], &mips->f[inst->src2], IRMULTIDOT_TERMS(inst->constant), (inst->constant & IRMULTIDOT_TRANSPOSED) != 0);
			if (const u32 skip = IRMULTIDOT_SKIP(inst->constant)) {
				for (int i = 0; i < 4; i++) {
					if (skip & (1 << i))
						mips->f[inst->dest + i] = 0.0f;
				}
			}
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_LoadFloat_LoadFloat_LoadFloat, IROp::OptAddConst)
		{
		{
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::SetConst, IROp::Store8)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U8(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::LoadVec4, IROp::NWG_FMov_FMov_FMov_FMov)
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy(&mips->f[inst->dest], space.GetPointerUnchecked(base), 4 * 4);
			inst++;
		}
		}
		{
		{
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Slt, IROp::NWG_ExitIfEq_Load32)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWSetConstStore32, IROp::AndConst)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::LoadFloat, IROp::OptExitToConstIfEqElse)
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_EXIT_CONST_ELSE(mips->r[inst->src1] == mips->r[inst->src2]);
		}
		IR_FUSED(IROp::OptAndConst, IROp::Store32)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::SetConst, IROp::ExitToReg)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::ExitToConstIfNeq, IROp::OptAddConst, IROp::ExitToConst)
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::LoadVec4, IROp::LoadVec4, IROp::LoadVec4, IROp::LoadVec4)
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy(&mips->f[inst->dest], space.GetPointerUnchecked(base), 4 * 4);
			inst++;
		}
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy(&mips->f[inst->dest], space.GetPointerUnchecked(base), 4 * 4);
			inst++;
		}
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy(&mips->f[inst->dest], space.GetPointerUnchecked(base), 4 * 4);
			inst++;
		}
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy(&mips->f[inst->dest], space.GetPointerUnchecked(base), 4 * 4);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::AddConst, IROp::Mov, IROp::NWSetConstExit)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::NWG_Store32_OptAddConst, IROp::NWG_OptAddConst_Store32, IROp::NWStore32x2, IROp::ExitToConstIfNeq)
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::FMul, IROp::FAdd)
		{
		{
			float a = mips->f[inst->src1];
			float b = mips->f[inst->src2];
			if ((b == 0.0f && my_isinf(a)) || (a == 0.0f && my_isinf(b))) {
				mips->fi[inst->dest] = 0x7fc00000;
			} else {
				mips->f[inst->dest] = a * b;
			}
		}
			inst++;
		}
		{
			mips->f[inst->dest] = mips->f[inst->src1] + mips->f[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::NWDcSetConst, IROp::ExitToReg)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::NWStore32x3, IROp::Store32, IROp::NWAndConstExitToReg)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::ShrImm, IROp::Or, IROp::ShlImm, IROp::NWMovx2)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::ExitToConstIfNeq, IROp::Sub, IROp::SltU)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::ShrImm, IROp::ShrImm, IROp::ShlImm, IROp::Or)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::ShrImm, IROp::AndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::Load16Ext, IROp::Store32, IROp::Load16Ext)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::SltU, IROp::XorConst, IROp::ExitToConstIfEq)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] ^ inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::LoadFloat, IROp::FMul)
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			float a = mips->f[inst->src1];
			float b = mips->f[inst->src2];
			if ((b == 0.0f && my_isinf(a)) || (a == 0.0f && my_isinf(b))) {
				mips->fi[inst->dest] = 0x7fc00000;
			} else {
				mips->f[inst->dest] = a * b;
			}
		}
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Dc_Load32_Load32, IROp::SltU, IROp::NWG_ExitIfNeq_Mov_Exit)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		}
		IR_FUSED(IROp::FCmp, IROp::FpCondToReg, IROp::ExitToConstIfEq)
		{
			switch (inst->dest) {
			case IRFpCompareMode::False:
				mips->fpcond = 0;
				break;
			case IRFpCompareMode::EitherUnordered:
			{
				float a = mips->f[inst->src1];
				float b = mips->f[inst->src2];
				mips->fpcond = !(a > b || a < b || a == b);
				break;
			}
			case IRFpCompareMode::EqualOrdered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2];
				break;
			case IRFpCompareMode::EqualUnordered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2] || my_isnan(mips->f[inst->src1]) || my_isnan(mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessEqualOrdered:
				mips->fpcond = mips->f[inst->src1] <= mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessEqualUnordered:
				mips->fpcond = !(mips->f[inst->src1] > mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessOrdered:
				mips->fpcond = mips->f[inst->src1] < mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessUnordered:
				mips->fpcond = !(mips->f[inst->src1] >= mips->f[inst->src2]);
				break;
			}
			inst++;
		}
		{
			mips->r[inst->dest] = mips->fpcond;
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32AddConst, IROp::NWJrRa)
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::NWG_Store32_Mov, IROp::NWG_Store32_Mov, IROp::NWStore32x3)
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
		}
		}
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
		}
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAndConst, IROp::ExitToConstIfEq)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Slt, IROp::NWG_ExitIfEq_Load32, IROp::ExitToConst)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32AddConst, IROp::NWAndConstExitToReg)
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::NWLoad32x3, IROp::NWG_OptAddConst_AndConst_ExitToReg)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			}
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		}
		IR_FUSED(IROp::ShrImm, IROp::Mult)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
		{
			s64 result = (s64)(s32)mips->r[inst->src1] * (s64)(s32)mips->r[inst->src2];
			memcpy(&mips->lo, &result, 8);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::ShlImm, IROp::ExitToConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::OptAddConst, IROp::NWG_Add_Store32, IROp::Slt, IROp::Store32)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_ExitIfNeq_Load32, IROp::NWLoad32x3, IROp::OptAddConst, IROp::NWJrRa)
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::SltConst, IROp::OptAddConst, IROp::ExitToConstIfNeq)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::NWSetConstx2, IROp::ExitToReg)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::NWG_ExitIfNeq_Load32, IROp::Load32, IROp::NWDcExitIfNeq, IROp::NWG_Load32_Exit)
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		}
		IR_FUSED(IROp::NWG_Dc_OptAddConst_Store32, IROp::Load32, IROp::NWSetConstx2)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::Load16)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::Mov)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::ExitToConstIfEq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::StoreVec4, IROp::StoreVec4, IROp::StoreVec4, IROp::StoreVec4)
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy((float *)space.GetPointerUnchecked(base), &mips->f[inst->dest], 4 * 4);
			inst++;
		}
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy((float *)space.GetPointerUnchecked(base), &mips->f[inst->dest], 4 * 4);
			inst++;
		}
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy((float *)space.GetPointerUnchecked(base), &mips->f[inst->dest], 4 * 4);
			inst++;
		}
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy((float *)space.GetPointerUnchecked(base), &mips->f[inst->dest], 4 * 4);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32x2, IROp::OptAddConst, IROp::NWJrRa)
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::NWDcMov, IROp::NWMovx2, IROp::Mov, IROp::NWSetConstExit)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::Mov, IROp::NWG_OptAddConst_AndConst_ExitToReg)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			}
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		}
		IR_FUSED(IROp::MfLo, IROp::SltU, IROp::SarImm, IROp::ExitToConstIfEq)
		{
			mips->r[inst->dest] = mips->lo;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfNeq, IROp::NWDcExitIfNeq)
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWLoad32x2, IROp::NWG_Store32_OptAddConst, IROp::NWG_OptAddConst_Store32, IROp::NWStore32x2)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ShrImm, IROp::AndConst, IROp::Or, IROp::ShrImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::Add, IROp::SltU, IROp::Load16)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OrConst, IROp::OrConst, IROp::NWSetConstx2, IROp::NWSetConstExitIfEq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::AddConst, IROp::NWStore32x2, IROp::NWDcExitIfEq)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::NWDcSetConstx2, IROp::ExitToReg)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot)
		{
			vfpu_multi_dot(&mips->f[inst->dest], &mips->f[inst->src1], &mips->f[inst->src2], IRMULTIDOT_TERMS(inst->constant), (inst->constant & IRMULTIDOT_TRANSPOSED) != 0);
			if (const u32 skip = IRMULTIDOT_SKIP(inst->constant)) {
				for (int i = 0; i < 4; i++) {
					if (skip & (1 << i))
						mips->f[inst->dest + i] = 0.0f;
				}
			}
			inst++;
		}
		{
			vfpu_multi_dot(&mips->f[inst->dest], &mips->f[inst->src1], &mips->f[inst->src2], IRMULTIDOT_TERMS(inst->constant), (inst->constant & IRMULTIDOT_TRANSPOSED) != 0);
			if (const u32 skip = IRMULTIDOT_SKIP(inst->constant)) {
				for (int i = 0; i < 4; i++) {
					if (skip & (1 << i))
						mips->f[inst->dest + i] = 0.0f;
				}
			}
			inst++;
		}
		{
			vfpu_multi_dot(&mips->f[inst->dest], &mips->f[inst->src1], &mips->f[inst->src2], IRMULTIDOT_TERMS(inst->constant), (inst->constant & IRMULTIDOT_TRANSPOSED) != 0);
			if (const u32 skip = IRMULTIDOT_SKIP(inst->constant)) {
				for (int i = 0; i < 4; i++) {
					if (skip & (1 << i))
						mips->f[inst->dest + i] = 0.0f;
				}
			}
			inst++;
		}
		{
			vfpu_multi_dot(&mips->f[inst->dest], &mips->f[inst->src1], &mips->f[inst->src2], IRMULTIDOT_TERMS(inst->constant), (inst->constant & IRMULTIDOT_TRANSPOSED) != 0);
			if (const u32 skip = IRMULTIDOT_SKIP(inst->constant)) {
				for (int i = 0; i < 4; i++) {
					if (skip & (1 << i))
						mips->f[inst->dest + i] = 0.0f;
				}
			}
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::AddConst, IROp::NWStore32x2, IROp::Load32)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::AddConst, IROp::Store32, IROp::NWSetConstExit)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::OrConst, IROp::ShrImm, IROp::AndConst, IROp::ShlImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::OrConst, IROp::OrConst, IROp::ShlImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::Or, IROp::OptAddConst, IROp::AndConst, IROp::Store32)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OrConst, IROp::AndConst, IROp::Load32, IROp::ShlImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::Sub, IROp::NWG_ShlImm_Add)
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Add, IROp::SltConst, IROp::Store32, IROp::NWG_SetConst_SetConst_ExitIfEq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::ShlImm, IROp::ShlImm, IROp::Or)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::FCmp, IROp::FpCondToReg, IROp::LoadFloat, IROp::OptExitToConstIfEqElse)
		{
			switch (inst->dest) {
			case IRFpCompareMode::False:
				mips->fpcond = 0;
				break;
			case IRFpCompareMode::EitherUnordered:
			{
				float a = mips->f[inst->src1];
				float b = mips->f[inst->src2];
				mips->fpcond = !(a > b || a < b || a == b);
				break;
			}
			case IRFpCompareMode::EqualOrdered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2];
				break;
			case IRFpCompareMode::EqualUnordered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2] || my_isnan(mips->f[inst->src1]) || my_isnan(mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessEqualOrdered:
				mips->fpcond = mips->f[inst->src1] <= mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessEqualUnordered:
				mips->fpcond = !(mips->f[inst->src1] > mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessOrdered:
				mips->fpcond = mips->f[inst->src1] < mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessUnordered:
				mips->fpcond = !(mips->f[inst->src1] >= mips->f[inst->src2]);
				break;
			}
			inst++;
		}
		{
			mips->r[inst->dest] = mips->fpcond;
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_EXIT_CONST_ELSE(mips->r[inst->src1] == mips->r[inst->src2]);
		}
		IR_FUSED(IROp::NWMovx2, IROp::Store32)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::StoreFloat, IROp::NWSetConstExit)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::OptAndConst, IROp::NWSetConstExitIfEq)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::FMul, IROp::FMul)
		{
		{
			float a = mips->f[inst->src1];
			float b = mips->f[inst->src2];
			if ((b == 0.0f && my_isinf(a)) || (a == 0.0f && my_isinf(b))) {
				mips->fi[inst->dest] = 0x7fc00000;
			} else {
				mips->f[inst->dest] = a * b;
			}
		}
			inst++;
		}
		{
		{
			float a = mips->f[inst->src1];
			float b = mips->f[inst->src2];
			if ((b == 0.0f && my_isinf(a)) || (a == 0.0f && my_isinf(b))) {
				mips->fi[inst->dest] = 0x7fc00000;
			} else {
				mips->f[inst->dest] = a * b;
			}
		}
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstStore32, IROp::AndConst, IROp::NWDcSetConst, IROp::ExitToReg)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::FMovFromGPR, IROp::FCvtSW, IROp::FCmp, IROp::FpCondToReg)
		{
			memcpy(&mips->f[inst->dest], &mips->r[inst->src1], 4);
			inst++;
		}
		{
			mips->f[inst->dest] = (float)mips->fs[inst->src1];
			inst++;
		}
		{
			switch (inst->dest) {
			case IRFpCompareMode::False:
				mips->fpcond = 0;
				break;
			case IRFpCompareMode::EitherUnordered:
			{
				float a = mips->f[inst->src1];
				float b = mips->f[inst->src2];
				mips->fpcond = !(a > b || a < b || a == b);
				break;
			}
			case IRFpCompareMode::EqualOrdered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2];
				break;
			case IRFpCompareMode::EqualUnordered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2] || my_isnan(mips->f[inst->src1]) || my_isnan(mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessEqualOrdered:
				mips->fpcond = mips->f[inst->src1] <= mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessEqualUnordered:
				mips->fpcond = !(mips->f[inst->src1] > mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessOrdered:
				mips->fpcond = mips->f[inst->src1] < mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessUnordered:
				mips->fpcond = !(mips->f[inst->src1] >= mips->f[inst->src2]);
				break;
			}
			inst++;
		}
		{
			mips->r[inst->dest] = mips->fpcond;
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::AndConst, IROp::NWDcSetConst, IROp::ExitToReg)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::AndConst, IROp::SetPC)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->pc = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::SetConstF, IROp::FCmp, IROp::FpCondToReg)
		{
			memcpy(&mips->f[inst->dest], &inst->constant, 4);
			inst++;
		}
		{
			switch (inst->dest) {
			case IRFpCompareMode::False:
				mips->fpcond = 0;
				break;
			case IRFpCompareMode::EitherUnordered:
			{
				float a = mips->f[inst->src1];
				float b = mips->f[inst->src2];
				mips->fpcond = !(a > b || a < b || a == b);
				break;
			}
			case IRFpCompareMode::EqualOrdered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2];
				break;
			case IRFpCompareMode::EqualUnordered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2] || my_isnan(mips->f[inst->src1]) || my_isnan(mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessEqualOrdered:
				mips->fpcond = mips->f[inst->src1] <= mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessEqualUnordered:
				mips->fpcond = !(mips->f[inst->src1] > mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessOrdered:
				mips->fpcond = mips->f[inst->src1] < mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessUnordered:
				mips->fpcond = !(mips->f[inst->src1] >= mips->f[inst->src2]);
				break;
			}
			inst++;
		}
		{
			mips->r[inst->dest] = mips->fpcond;
			IR_NEXT;
		}
		IR_FUSED(IROp::FpCondToReg, IROp::ExitToConstIfNeq)
		{
			mips->r[inst->dest] = mips->fpcond;
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Store32_Mov, IROp::NWSetConstExit)
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::ShrImm, IROp::NWSetConstExitIfEq, IROp::ShlImm, IROp::Or)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::FCmp, IROp::FpCondToReg, IROp::SetConst, IROp::OptExitToConstIfNeqElse)
		{
			switch (inst->dest) {
			case IRFpCompareMode::False:
				mips->fpcond = 0;
				break;
			case IRFpCompareMode::EitherUnordered:
			{
				float a = mips->f[inst->src1];
				float b = mips->f[inst->src2];
				mips->fpcond = !(a > b || a < b || a == b);
				break;
			}
			case IRFpCompareMode::EqualOrdered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2];
				break;
			case IRFpCompareMode::EqualUnordered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2] || my_isnan(mips->f[inst->src1]) || my_isnan(mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessEqualOrdered:
				mips->fpcond = mips->f[inst->src1] <= mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessEqualUnordered:
				mips->fpcond = !(mips->f[inst->src1] > mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessOrdered:
				mips->fpcond = mips->f[inst->src1] < mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessUnordered:
				mips->fpcond = !(mips->f[inst->src1] >= mips->f[inst->src2]);
				break;
			}
			inst++;
		}
		{
			mips->r[inst->dest] = mips->fpcond;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			IR_EXIT_CONST_ELSE(mips->r[inst->src1] != mips->r[inst->src2]);
		}
		IR_FUSED(IROp::NWDcMov, IROp::NWG_ExitIfEq_Mov)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32AddConst, IROp::NWJrRa)
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::Add, IROp::Load8, IROp::NWG_ExitIfNeq_Load32, IROp::ExitToConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::OptAndConst, IROp::Store32, IROp::OptAndConst, IROp::ExitToConstIfNeq)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::ShrImm, IROp::Mov, IROp::ShrImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::ShlImm, IROp::OrConst, IROp::NWStore32x3)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::NWG_AddConst_Load32)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWDcOptAddConst, IROp::SltConst, IROp::OptAddConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::And, IROp::AddConst, IROp::NWSetConstx2, IROp::NWSetConstExit)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::Store8, IROp::Store8, IROp::Store8, IROp::Store8)
		{
			space.WriteUnchecked_U8(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U8(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U8(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U8(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAndConst, IROp::Store16)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U16(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::StoreVec4, IROp::NWAndConstExitToReg)
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy((float *)space.GetPointerUnchecked(base), &mips->f[inst->dest], 4 * 4);
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::StoreFloat, IROp::LoadFloat, IROp::StoreFloat, IROp::LoadFloat)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::SetConstF, IROp::FMul)
		{
			memcpy(&mips->f[inst->dest], &inst->constant, 4);
			inst++;
		}
		{
		{
			float a = mips->f[inst->src1];
			float b = mips->f[inst->src2];
			if ((b == 0.0f && my_isinf(a)) || (a == 0.0f && my_isinf(b))) {
				mips->fi[inst->dest] = 0x7fc00000;
			} else {
				mips->f[inst->dest] = a * b;
			}
		}
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::ExitToConstIfEq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Vec4Sge, IROp::FNeg, IROp::FNeg, IROp::FNeg)
		{
		{
			float result[4];
			for (int i = 0; i < 4; i++)
				result[i] = mips->f[inst->src1 + i] >= mips->f[inst->src2 + i] ? 1.0f : 0.0f;
			memcpy(&mips->f[inst->dest], result, sizeof(result));
			inst++;
		}
		}
		{
			mips->f[inst->dest] = -mips->f[inst->src1];
			inst++;
		}
		{
			mips->f[inst->dest] = -mips->f[inst->src1];
			inst++;
		}
		{
			mips->f[inst->dest] = -mips->f[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::FNeg, IROp::Vec4Slt, IROp::Vec4Pack31To8, IROp::Vec4Pack31To8)
		{
			mips->f[inst->dest] = -mips->f[inst->src1];
			inst++;
		}
		{
		{
			float result[4];
			for (int i = 0; i < 4; i++)
				result[i] = mips->f[inst->src1 + i] < mips->f[inst->src2 + i] ? 1.0f : 0.0f;
			memcpy(&mips->f[inst->dest], result, sizeof(result));
			inst++;
		}
		}
		{
		{
#if PPSSPP_ARCH(SSE2)
			__m128i src = _mm_loadu_si128((__m128i *) & mips->fi[inst->src1]);
			src = _mm_srai_epi32(src, 23);
			src = _mm_packs_epi32(src, src);
			src = _mm_packus_epi16(src, src);
			mips->fi[inst->dest] = (u32)_mm_cvtsi128_si32(src);
#elif PPSSPP_ARCH(ARM_NEON)
			int32x4_t value = vmaxq_s32(vld1q_s32((const int32_t *)&mips->fi[inst->src1]), vdupq_n_s32(0));
			uint32x4_t shifted = vshlq_n_u32(vreinterpretq_u32_s32(value), 1);
			uint16x4_t halved = vshrn_n_u32(shifted, 16);
			uint8x8_t halvedAgain = vshrn_n_u16(vcombine_u16(halved, vdup_n_u16(0)), 8);
			mips->fi[inst->dest] = vget_lane_u32(vreinterpret_u32_u8(halvedAgain), 0);
#else
			u32 val = 0;
			for (int i = 0; i < 4; i++) {
				const u32 lane = mips->fi[(u32)inst->src1 + i];
				if ((s32)lane > 0)
					val |= ((lane >> 23) & 0xFF) << (8 * i);
			}
			mips->fi[(u32)inst->dest] = val;
#endif
			inst++;
		}
		}
		{
		{
#if PPSSPP_ARCH(SSE2)
			__m128i src = _mm_loadu_si128((__m128i *) & mips->fi[inst->src1]);
			src = _mm_srai_epi32(src, 23);
			src = _mm_packs_epi32(src, src);
			src = _mm_packus_epi16(src, src);
			mips->fi[inst->dest] = (u32)_mm_cvtsi128_si32(src);
#elif PPSSPP_ARCH(ARM_NEON)
			int32x4_t value = vmaxq_s32(vld1q_s32((const int32_t *)&mips->fi[inst->src1]), vdupq_n_s32(0));
			uint32x4_t shifted = vshlq_n_u32(vreinterpretq_u32_s32(value), 1);
			uint16x4_t halved = vshrn_n_u32(shifted, 16);
			uint8x8_t halvedAgain = vshrn_n_u16(vcombine_u16(halved, vdup_n_u16(0)), 8);
			mips->fi[inst->dest] = vget_lane_u32(vreinterpret_u32_u8(halvedAgain), 0);
#else
			u32 val = 0;
			for (int i = 0; i < 4; i++) {
				const u32 lane = mips->fi[(u32)inst->src1 + i];
				if ((s32)lane > 0)
					val |= ((lane >> 23) & 0xFF) << (8 * i);
			}
			mips->fi[(u32)inst->dest] = val;
#endif
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWStoreFloatx2, IROp::NWAndConstExitToReg)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::OptAddConst, IROp::Add)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::Or, IROp::Mov, IROp::NWSetConstExitIfNeq)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::AndConst, IROp::SetConst, IROp::ExitToReg)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::ExitToConstIfNeq, IROp::SltConst)
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Sub, IROp::Sub, IROp::Or, IROp::Or)
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfEq, IROp::NWDcExitIfEq)
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcOptAddConst, IROp::SltUConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcSetConstx2, IROp::ExitToConstIfEq, IROp::NWDcSetConstx2, IROp::ExitToConstIfEq)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::SltU, IROp::NWDcExitIfEq, IROp::NWMovx2, IROp::NWMovx2)
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWMovx2, IROp::NWDcExitIfEq, IROp::SltU, IROp::NWDcExit)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::ExitToConstIfEq, IROp::Load16)
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::ShlImm, IROp::Sub, IROp::Add)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::Slt, IROp::OptAddConst, IROp::ExitToConstIfNeq)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_OptAddConst_Store32, IROp::NWG_OptAddConst_Store32, IROp::NWStore32x2, IROp::OptAddConst)
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoadFloat, IROp::FCmp, IROp::FpCondToReg)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			switch (inst->dest) {
			case IRFpCompareMode::False:
				mips->fpcond = 0;
				break;
			case IRFpCompareMode::EitherUnordered:
			{
				float a = mips->f[inst->src1];
				float b = mips->f[inst->src2];
				mips->fpcond = !(a > b || a < b || a == b);
				break;
			}
			case IRFpCompareMode::EqualOrdered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2];
				break;
			case IRFpCompareMode::EqualUnordered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2] || my_isnan(mips->f[inst->src1]) || my_isnan(mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessEqualOrdered:
				mips->fpcond = mips->f[inst->src1] <= mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessEqualUnordered:
				mips->fpcond = !(mips->f[inst->src1] > mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessOrdered:
				mips->fpcond = mips->f[inst->src1] < mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessUnordered:
				mips->fpcond = !(mips->f[inst->src1] >= mips->f[inst->src2]);
				break;
			}
			inst++;
		}
		{
			mips->r[inst->dest] = mips->fpcond;
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAndConst, IROp::Or, IROp::ShrImm, IROp::Or)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::FMovToGPR, IROp::LoadVec4, IROp::FMovToGPR, IROp::FMovToGPR)
		{
			memcpy(&mips->r[inst->dest], &mips->f[inst->src1], 4);
			inst++;
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy(&mips->f[inst->dest], space.GetPointerUnchecked(base), 4 * 4);
			inst++;
		}
		}
		{
			memcpy(&mips->r[inst->dest], &mips->f[inst->src1], 4);
			inst++;
		}
		{
			memcpy(&mips->r[inst->dest], &mips->f[inst->src1], 4);
			IR_NEXT;
		}
		IR_FUSED(IROp::FRecip, IROp::ShrImm, IROp::ShrImm, IROp::OptAndConst)
		{
			mips->f[inst->dest] = vfpu_rcp(mips->f[inst->src1]);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::SetConst, IROp::OptExitToConstIfEqElse)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			IR_EXIT_CONST_ELSE(mips->r[inst->src1] == mips->r[inst->src2]);
		}
		IR_FUSED(IROp::NWG_Dc_Load32_Load32, IROp::Load32)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::StoreFloat, IROp::SetConstF, IROp::StoreFloat, IROp::NWG_Store32_Mov)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			memcpy(&mips->f[inst->dest], &inst->constant, 4);
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::AndConst, IROp::NWG_LoadFloat_LoadFloat_LoadFloat, IROp::OptAddConst, IROp::NWStoreFloatx2)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
		{
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::AddConst, IROp::NWSetConstx2, IROp::ExitToConstIfNeq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstx2, IROp::ExitToConstIfNeq, IROp::OptAddConst, IROp::OptAndConst)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAndConst, IROp::And, IROp::Or, IROp::Store8)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			space.WriteUnchecked_U8(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::FMul, IROp::FMul, IROp::FMul, IROp::FMul)
		{
		{
			float a = mips->f[inst->src1];
			float b = mips->f[inst->src2];
			if ((b == 0.0f && my_isinf(a)) || (a == 0.0f && my_isinf(b))) {
				mips->fi[inst->dest] = 0x7fc00000;
			} else {
				mips->f[inst->dest] = a * b;
			}
		}
			inst++;
		}
		{
		{
			float a = mips->f[inst->src1];
			float b = mips->f[inst->src2];
			if ((b == 0.0f && my_isinf(a)) || (a == 0.0f && my_isinf(b))) {
				mips->fi[inst->dest] = 0x7fc00000;
			} else {
				mips->f[inst->dest] = a * b;
			}
		}
			inst++;
		}
		{
		{
			float a = mips->f[inst->src1];
			float b = mips->f[inst->src2];
			if ((b == 0.0f && my_isinf(a)) || (a == 0.0f && my_isinf(b))) {
				mips->fi[inst->dest] = 0x7fc00000;
			} else {
				mips->f[inst->dest] = a * b;
			}
		}
			inst++;
		}
		{
		{
			float a = mips->f[inst->src1];
			float b = mips->f[inst->src2];
			if ((b == 0.0f && my_isinf(a)) || (a == 0.0f && my_isinf(b))) {
				mips->fi[inst->dest] = 0x7fc00000;
			} else {
				mips->f[inst->dest] = a * b;
			}
		}
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_LoadFloat_LoadFloat_LoadFloat, IROp::LoadFloat)
		{
		{
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Sub, IROp::SarImm, IROp::Mov, IROp::Add)
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::ExitToConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::OptOrConst, IROp::NWG_OptAddConst_Store32)
		{
			mips->r[inst->dest] |= inst->constant;
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Load32, IROp::ExitToConstIfEq)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcExitIfEq, IROp::NWLoad32x3)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load16Ext, IROp::NWG_ShlImm_Add, IROp::Load16Ext)
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			IR_NEXT;
		}
		IR_FUSED(IROp::OptOrConst, IROp::NWStore32Load32, IROp::ShrImm, IROp::OptOrConst)
		{
			mips->r[inst->dest] |= inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] |= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWMovx2, IROp::ExitToConstIfEq, IROp::SltU, IROp::NWDcExit)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::Load32, IROp::NWSetConstExitIfNeq)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::SltConst, IROp::NWSetConstx2, IROp::NWSetConstExitIfEq, IROp::Load32)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::NWG_ShlImm_Add_Load32, IROp::NWG_OptAddConst_Store32, IROp::NWJrRa)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::Mov, IROp::NWG_ShlImm_Add, IROp::Mov)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Add_Store32, IROp::Load32, IROp::NWG_ShlImm_Add_Load32, IROp::NWG_Add_Store32)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::OrConst, IROp::ShlImm, IROp::OrConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::OptAndConst, IROp::ShrImm, IROp::OptAndConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::NWG_SetConst_SetConst_Exit)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		}
		IR_FUSED(IROp::OptAndConst, IROp::OptAddConst)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::FAdd, IROp::AndConst, IROp::SetConst, IROp::ExitToReg)
		{
			mips->f[inst->dest] = mips->f[inst->src1] + mips->f[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::ShlImm, IROp::AddConst, IROp::LoadFloat, IROp::SetConstF)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			memcpy(&mips->f[inst->dest], &inst->constant, 4);
			IR_NEXT;
		}
		IR_FUSED(IROp::SltConst, IROp::ExitToConstIfEq, IROp::SltConst, IROp::ExitToConst)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			inst++;
		}
		{
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32x2)
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Mov_Store32, IROp::NWStore32Load32)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load16, IROp::ExitToConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::Load32, IROp::Load16)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OrConst, IROp::OptAddConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcMov, IROp::ExitToConstIfEq)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::ExitToConstIfEq)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Vec4VfpuMultiDot, IROp::OptAddConst, IROp::OptAddConst, IROp::ExitToConstIfGtZ)
		{
			vfpu_multi_dot(&mips->f[inst->dest], &mips->f[inst->src1], &mips->f[inst->src2], IRMULTIDOT_TERMS(inst->constant), (inst->constant & IRMULTIDOT_TRANSPOSED) != 0);
			if (const u32 skip = IRMULTIDOT_SKIP(inst->constant)) {
				for (int i = 0; i < 4; i++) {
					if (skip & (1 << i))
						mips->f[inst->dest + i] = 0.0f;
				}
			}
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			if ((s32)mips->r[inst->src1] > 0)
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::FNeg, IROp::FMov)
		{
			mips->f[inst->dest] = -mips->f[inst->src1];
			inst++;
		}
		{
			mips->f[inst->dest] = mips->f[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStore32Load32, IROp::Sub, IROp::Mult, IROp::MfLo)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
		{
			s64 result = (s64)(s32)mips->r[inst->src1] * (s64)(s32)mips->r[inst->src2];
			memcpy(&mips->lo, &result, 8);
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->lo;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWLoad32x2, IROp::Sub, IROp::Mult, IROp::MfLo)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
		{
			s64 result = (s64)(s32)mips->r[inst->src1] * (s64)(s32)mips->r[inst->src2];
			memcpy(&mips->lo, &result, 8);
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->lo;
			IR_NEXT;
		}
		IR_FUSED(IROp::Mult, IROp::MfLo, IROp::Sub, IROp::ExitToConstIfGeZ)
		{
		{
			s64 result = (s64)(s32)mips->r[inst->src1] * (s64)(s32)mips->r[inst->src2];
			memcpy(&mips->lo, &result, 8);
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->lo;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
			if ((s32)mips->r[inst->src1] >= 0)
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Add, IROp::Mult, IROp::MfLo, IROp::Add)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
		{
			s64 result = (s64)(s32)mips->r[inst->src1] * (s64)(s32)mips->r[inst->src2];
			memcpy(&mips->lo, &result, 8);
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->lo;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::Load16Ext, IROp::NWG_ShlImm_Add, IROp::Load16Ext)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::NWG_Store32_OptAddConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWDcOptAddConst, IROp::ExitToConstIfEq, IROp::Load8, IROp::NWDcSetConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::MfLo, IROp::MfHi)
		{
			mips->r[inst->dest] = mips->lo;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->hi;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcSetConstx2, IROp::NWG_SetConst_SetConst_Exit)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::NWSetConstExit)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::FMul, IROp::FSub)
		{
		{
			float a = mips->f[inst->src1];
			float b = mips->f[inst->src2];
			if ((b == 0.0f && my_isinf(a)) || (a == 0.0f && my_isinf(b))) {
				mips->fi[inst->dest] = 0x7fc00000;
			} else {
				mips->f[inst->dest] = a * b;
			}
		}
			inst++;
		}
		{
			mips->f[inst->dest] = mips->f[inst->src1] - mips->f[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstx2, IROp::ExitToConstIfLeZ, IROp::Load32, IROp::Sub)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			if ((s32)mips->r[inst->src1] <= 0)
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Slt, IROp::NWDcSetConstx2, IROp::NWG_ExitIfNeq_Load32, IROp::Store32)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Add_Store32, IROp::Mov, IROp::NWLoad32AddConst, IROp::NWJrRa)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::Store32, IROp::AddConst, IROp::OptAndConst, IROp::NWG_Store32_Mov)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::ShrImm, IROp::OptOrConst, IROp::NWStore32Load32, IROp::ShrImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] |= inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::XorConst, IROp::OptFCvtSWFromGPR)
		{
			mips->r[inst->dest] = mips->r[inst->src1] ^ inst->constant;
			inst++;
		}
		{
			mips->f[inst->dest] = (float)(int)mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::NWG_ExitIfEq_Mov)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::OptAddConst, IROp::OptAddConst, IROp::OptAddConst)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::And, IROp::NWG_ExitIfEq_Load32)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & mips->r[inst->src2];
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWLoadFloatx2, IROp::NWG_OptAddConst_AndConst_ExitToReg)
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			}
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		}
		IR_FUSED(IROp::OptAddConst, IROp::NWG_OptAddConst_Store32)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::ExitToConstIfNeq, IROp::NWLoadFloatx2)
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::FpCondToReg, IROp::Store32)
		{
			mips->r[inst->dest] = mips->fpcond;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::NWG_AddConst_Load32)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWDcMov, IROp::AndConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Dc_OptAddConst_Store32, IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::NWG_Add_Load32)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWG_Dc_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::Load32)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Add, IROp::ExitToConstIfEq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcOptAddConst, IROp::AndConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcMov, IROp::OptAndConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::FpCondToReg, IROp::NWSetConstExitIfEq)
		{
			mips->r[inst->dest] = mips->fpcond;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Add, IROp::Load16Ext)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcSetConstx2, IROp::OptExitToConstIfNeqElse)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			IR_EXIT_CONST_ELSE(mips->r[inst->src1] != mips->r[inst->src2]);
		}
		IR_FUSED(IROp::Load32, IROp::ShrImm)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Store32_OptAddConst, IROp::NWLoad32AddConst)
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcSetConstx2, IROp::NWSetConstExitIfNeq)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStore32Load32, IROp::ShrImm, IROp::OptOrConst, IROp::NWStore32Load32)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] |= inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::SetConst, IROp::Shl)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (mips->r[inst->src2] & 31);
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAndConst, IROp::NWG_Dc_SetConst_ExitIfEq)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::ShlImm, IROp::OptOrConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] |= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Dc_OptAddConst_Store32, IROp::NWG_Store32_Mov)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::AndConst, IROp::OptAndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcMov, IROp::Load32)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Add_Store32, IROp::Slt, IROp::Store32)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Slt, IROp::Add)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfEq, IROp::Sub)
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::StoreFloat, IROp::OptAddConst, IROp::StoreFloat, IROp::OptAddConst)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::NWG_ExitIfEq_Load32)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::OptAndConst, IROp::NWG_SetConst_SetConst_ExitIfEq)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWDcMov, IROp::NWG_SetConst_SetConst_Exit)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		}
		IR_FUSED(IROp::Store8, IROp::SltU)
		{
			space.WriteUnchecked_U8(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::NWG_ExitIfNeq_Load32)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWDcMov, IROp::ExitToConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::And, IROp::And)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Sub, IROp::SltConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::OptOrConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] |= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::SetConst, IROp::Store16)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U16(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::ShlImm, IROp::Sub)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::NWSetConstExitIfEq)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::FSub, IROp::FSub, IROp::FSub)
		{
			mips->f[inst->dest] = mips->f[inst->src1] - mips->f[inst->src2];
			inst++;
		}
		{
			mips->f[inst->dest] = mips->f[inst->src1] - mips->f[inst->src2];
			inst++;
		}
		{
			mips->f[inst->dest] = mips->f[inst->src1] - mips->f[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::Store32, IROp::AddConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::FMovToGPR, IROp::Store32)
		{
			memcpy(&mips->r[inst->dest], &mips->f[inst->src1], 4);
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_LoadFloat_LoadFloat_LoadFloat, IROp::NWLoadFloatx2)
		{
		{
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcExitIfEq, IROp::Load8)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStoreFloatx2, IROp::NWStoreFloatx2, IROp::NWStoreFloatx2, IROp::NWStoreFloatx2)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::NWDcExitIfEq)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::Add)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::FMov, IROp::SetConstF)
		{
			mips->f[inst->dest] = mips->f[inst->src1];
			inst++;
		}
		{
			memcpy(&mips->f[inst->dest], &inst->constant, 4);
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::NWG_ShlImm_Add)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Store32, IROp::Load8)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstStore32, IROp::NWSetConstStore32, IROp::NWSetConstStore32, IROp::NWSetConstStore32)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Or, IROp::AndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::OptAddConst, IROp::ExitToConstIfGtZ)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			if ((s32)mips->r[inst->src1] > 0)
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::Store16)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U16(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Store32_OptAddConst, IROp::Load32)
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::FMul, IROp::FMul, IROp::FMul)
		{
		{
			float a = mips->f[inst->src1];
			float b = mips->f[inst->src2];
			if ((b == 0.0f && my_isinf(a)) || (a == 0.0f && my_isinf(b))) {
				mips->fi[inst->dest] = 0x7fc00000;
			} else {
				mips->f[inst->dest] = a * b;
			}
		}
			inst++;
		}
		{
		{
			float a = mips->f[inst->src1];
			float b = mips->f[inst->src2];
			if ((b == 0.0f && my_isinf(a)) || (a == 0.0f && my_isinf(b))) {
				mips->fi[inst->dest] = 0x7fc00000;
			} else {
				mips->f[inst->dest] = a * b;
			}
		}
			inst++;
		}
		{
		{
			float a = mips->f[inst->src1];
			float b = mips->f[inst->src2];
			if ((b == 0.0f && my_isinf(a)) || (a == 0.0f && my_isinf(b))) {
				mips->fi[inst->dest] = 0x7fc00000;
			} else {
				mips->f[inst->dest] = a * b;
			}
		}
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcMov, IROp::AddConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::LoadFloat, IROp::FSub)
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->f[inst->dest] = mips->f[inst->src1] - mips->f[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWLoad32x2, IROp::AddConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::FMov, IROp::FNeg)
		{
			mips->f[inst->dest] = mips->f[inst->src1];
			inst++;
		}
		{
			mips->f[inst->dest] = -mips->f[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::FSub, IROp::LoadFloat)
		{
			mips->f[inst->dest] = mips->f[inst->src1] - mips->f[inst->src2];
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcSetConst, IROp::NWG_ExitIfNeq_Load32)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWStore32Load32, IROp::NWLoad32x2)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::Load8)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::Add)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Shl, IROp::And)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (mips->r[inst->src2] & 31);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcOptAddConst, IROp::Slt, IROp::OptAddConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Mult, IROp::MfLo, IROp::SarImm, IROp::Store16)
		{
		{
			s64 result = (s64)(s32)mips->r[inst->src1] * (s64)(s32)mips->r[inst->src2];
			memcpy(&mips->lo, &result, 8);
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->lo;
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			space.WriteUnchecked_U16(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::MfLo, IROp::SarImm, IROp::Store16, IROp::OptAddConst)
		{
			mips->r[inst->dest] = mips->lo;
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			space.WriteUnchecked_U16(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcMov, IROp::NWG_Load32_Load32_Load32_Load32)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::ExitToConstIfNeq)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Add, IROp::Load16)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Load8, IROp::Load32)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::OptAndConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::NWG_Mov_Store32)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::AddConst, IROp::NWMovx2)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Dc_OptAddConst_Store32, IROp::Mov)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::SltUConst, IROp::NWSetConstExitIfEq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] < inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfEq, IROp::SltConst)
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::ExitToConstIfNeq)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::StoreFloat, IROp::NWStore32x3)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::AddConst, IROp::NWStore32x2)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Or, IROp::OptOrConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] |= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::ShrImm)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWLoad32x2, IROp::ShlImm)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::Or, IROp::NWStore32Load32)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ShrImm, IROp::OptOrConst, IROp::NWStore32Load32)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] |= inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::SltConst, IROp::NWDcSetConst)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::SltConst, IROp::Add)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Add, IROp::ExitToConstIfNeq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OrConst, IROp::OrConst, IROp::NWSetConstx2)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::AndConst, IROp::OrConst, IROp::OrConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::FpCondToReg, IROp::Load32)
		{
			mips->r[inst->dest] = mips->fpcond;
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Store32_OptAddConst, IROp::NWG_OptAddConst_Store32, IROp::NWStore32x2)
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::ShlImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::StoreFloat, IROp::Store16)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U16(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::FMul, IROp::LoadFloat)
		{
		{
			float a = mips->f[inst->src1];
			float b = mips->f[inst->src2];
			if ((b == 0.0f && my_isinf(a)) || (a == 0.0f && my_isinf(b))) {
				mips->fi[inst->dest] = 0x7fc00000;
			} else {
				mips->f[inst->dest] = a * b;
			}
		}
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::LoadFloat, IROp::StoreFloat, IROp::LoadFloat, IROp::StoreFloat)
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::LoadFloat, IROp::FCmp, IROp::FpCondToReg)
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			switch (inst->dest) {
			case IRFpCompareMode::False:
				mips->fpcond = 0;
				break;
			case IRFpCompareMode::EitherUnordered:
			{
				float a = mips->f[inst->src1];
				float b = mips->f[inst->src2];
				mips->fpcond = !(a > b || a < b || a == b);
				break;
			}
			case IRFpCompareMode::EqualOrdered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2];
				break;
			case IRFpCompareMode::EqualUnordered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2] || my_isnan(mips->f[inst->src1]) || my_isnan(mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessEqualOrdered:
				mips->fpcond = mips->f[inst->src1] <= mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessEqualUnordered:
				mips->fpcond = !(mips->f[inst->src1] > mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessOrdered:
				mips->fpcond = mips->f[inst->src1] < mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessUnordered:
				mips->fpcond = !(mips->f[inst->src1] >= mips->f[inst->src2]);
				break;
			}
			inst++;
		}
		{
			mips->r[inst->dest] = mips->fpcond;
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::NWSetConstx2)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::NWSetConstStore32)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::ExitToConstIfNeq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::AndConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::StoreFloat, IROp::Mov)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_ExitIfEq_Load32, IROp::Load32)
		{
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Store16, IROp::SltConst)
		{
			space.WriteUnchecked_U16(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::SetConst, IROp::Load32Right, IROp::SetConst, IROp::Load32Right)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
		{
			u32 addr = mips->r[inst->src1] + inst->constant;
			u32 shift = (addr & 3) * 8;
			u32 mem = space.ReadUnchecked_U32(addr & 0xfffffffc);
			u32 destMask = 0xffffff00 << (24 - shift);
			mips->r[inst->dest] = (mips->r[inst->dest] & destMask) | (mem >> shift);
			inst++;
		}
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
		{
			u32 addr = mips->r[inst->src1] + inst->constant;
			u32 shift = (addr & 3) * 8;
			u32 mem = space.ReadUnchecked_U32(addr & 0xfffffffc);
			u32 destMask = 0xffffff00 << (24 - shift);
			mips->r[inst->dest] = (mips->r[inst->dest] & destMask) | (mem >> shift);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWStore32Load32, IROp::Load32)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstStore32, IROp::AddConst)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Slt, IROp::NWSetConstExitIfEq)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::ShrImm)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_ExitIfEq_Mov, IROp::NWG_Load32_Load32_Load32_Load32)
		{
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Load32, IROp::ExitToConstIfNeq)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::NWG_Add_Store32)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWLoadFloatx2, IROp::FMul)
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			float a = mips->f[inst->src1];
			float b = mips->f[inst->src2];
			if ((b == 0.0f && my_isinf(a)) || (a == 0.0f && my_isinf(b))) {
				mips->fi[inst->dest] = 0x7fc00000;
			} else {
				mips->f[inst->dest] = a * b;
			}
		}
			IR_NEXT;
		}
		IR_FUSED(IROp::FMovToGPR, IROp::OptAndConst)
		{
			memcpy(&mips->r[inst->dest], &mips->f[inst->src1], 4);
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWLoad32x2, IROp::NWG_ShlImm_Add)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::SltU, IROp::Mov)
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::SetConst, IROp::OptExitToConstIfNeqElse)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			IR_EXIT_CONST_ELSE(mips->r[inst->src1] != mips->r[inst->src2]);
		}
		IR_FUSED(IROp::Vec4Pack31To8, IROp::FMovToGPR)
		{
		{
#if PPSSPP_ARCH(SSE2)
			__m128i src = _mm_loadu_si128((__m128i *) & mips->fi[inst->src1]);
			src = _mm_srai_epi32(src, 23);
			src = _mm_packs_epi32(src, src);
			src = _mm_packus_epi16(src, src);
			mips->fi[inst->dest] = (u32)_mm_cvtsi128_si32(src);
#elif PPSSPP_ARCH(ARM_NEON)
			int32x4_t value = vmaxq_s32(vld1q_s32((const int32_t *)&mips->fi[inst->src1]), vdupq_n_s32(0));
			uint32x4_t shifted = vshlq_n_u32(vreinterpretq_u32_s32(value), 1);
			uint16x4_t halved = vshrn_n_u32(shifted, 16);
			uint8x8_t halvedAgain = vshrn_n_u16(vcombine_u16(halved, vdup_n_u16(0)), 8);
			mips->fi[inst->dest] = vget_lane_u32(vreinterpret_u32_u8(halvedAgain), 0);
#else
			u32 val = 0;
			for (int i = 0; i < 4; i++) {
				const u32 lane = mips->fi[(u32)inst->src1 + i];
				if ((s32)lane > 0)
					val |= ((lane >> 23) & 0xFF) << (8 * i);
			}
			mips->fi[(u32)inst->dest] = val;
#endif
			inst++;
		}
		}
		{
			memcpy(&mips->r[inst->dest], &mips->f[inst->src1], 4);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcOptAddConst, IROp::NWMovx2)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAndConst, IROp::NWDcExitIfNeq)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32Right, IROp::Load32Right)
		{
		{
			u32 addr = mips->r[inst->src1] + inst->constant;
			u32 shift = (addr & 3) * 8;
			u32 mem = space.ReadUnchecked_U32(addr & 0xfffffffc);
			u32 destMask = 0xffffff00 << (24 - shift);
			mips->r[inst->dest] = (mips->r[inst->dest] & destMask) | (mem >> shift);
			inst++;
		}
		}
		{
		{
			u32 addr = mips->r[inst->src1] + inst->constant;
			u32 shift = (addr & 3) * 8;
			u32 mem = space.ReadUnchecked_U32(addr & 0xfffffffc);
			u32 destMask = 0xffffff00 << (24 - shift);
			mips->r[inst->dest] = (mips->r[inst->dest] & destMask) | (mem >> shift);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWStore32Load32, IROp::NWStore32Load32, IROp::NWStore32Load32, IROp::NWStore32Load32)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::Store8)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U8(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Dc_OptAddConst_Store32, IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Store16, IROp::Load16Ext)
		{
			space.WriteUnchecked_U16(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Dc_OptAddConst_Store32, IROp::OptAddConst)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::XorConst, IROp::OptAndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] ^ inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Load8Ext, IROp::Mov)
		{
			mips->r[inst->dest] = SignExtend8ToU32(space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant));
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAndConst, IROp::Load32)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::NWG_ExitIfNeq_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWG_AddConst_Load32, IROp::NWLoad32x2)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Store8, IROp::Load32)
		{
			space.WriteUnchecked_U8(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load16, IROp::Load32)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::NWStore32x3)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfEq, IROp::Add)
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_ShlImm_Add, IROp::Store32)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
		}
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Sub, IROp::ShlImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::Store32)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::NWG_Store32_Mov)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Mult, IROp::MfLo, IROp::SltU, IROp::SarImm)
		{
		{
			s64 result = (s64)(s32)mips->r[inst->src1] * (s64)(s32)mips->r[inst->src2];
			memcpy(&mips->lo, &result, 8);
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->lo;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::LoadVec4, IROp::LoadVec4, IROp::LoadVec4)
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy(&mips->f[inst->dest], space.GetPointerUnchecked(base), 4 * 4);
			inst++;
		}
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy(&mips->f[inst->dest], space.GetPointerUnchecked(base), 4 * 4);
			inst++;
		}
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy(&mips->f[inst->dest], space.GetPointerUnchecked(base), 4 * 4);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWDcMov, IROp::OptAddConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Dc_OptAddConst_Store32, IROp::NWStore32x3)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Mov_Store32, IROp::Mov)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::Slt, IROp::OptAddConst, IROp::ExitToConstIfNeq)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::Slt)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWLoad32x2, IROp::Sub)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcMov, IROp::LoadVec4)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy(&mips->f[inst->dest], space.GetPointerUnchecked(base), 4 * 4);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::AndConst, IROp::NWG_ExitIfEq_Load32)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWDcLoadFloat, IROp::StoreFloat)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::FRound, IROp::FRound, IROp::FRound, IROp::FRound)
		{
			mips->fs[inst->dest] = SaturatedFloatToInt(round_ieee_754(FlushForConversion(mips, mips->f[inst->src1])));
			inst++;
		}
		{
			mips->fs[inst->dest] = SaturatedFloatToInt(round_ieee_754(FlushForConversion(mips, mips->f[inst->src1])));
			inst++;
		}
		{
			mips->fs[inst->dest] = SaturatedFloatToInt(round_ieee_754(FlushForConversion(mips, mips->f[inst->src1])));
			inst++;
		}
		{
			mips->fs[inst->dest] = SaturatedFloatToInt(round_ieee_754(FlushForConversion(mips, mips->f[inst->src1])));
			IR_NEXT;
		}
		IR_FUSED(IROp::Vec2Unpack16To32, IROp::Vec2Unpack16To32, IROp::Vec2Unpack16To32, IROp::Vec2Unpack16To32)
		{
		{
			const u32 dest = inst->dest;
			const u32 src1 = inst->src1;
			const u32 temp0 = (mips->fi[src1] << 16);
			const u32 temp1 = (mips->fi[src1] & 0xFFFF0000);
			mips->fi[dest] = temp0;
			mips->fi[dest + 1] = temp1;
			inst++;
		}
		}
		{
		{
			const u32 dest = inst->dest;
			const u32 src1 = inst->src1;
			const u32 temp0 = (mips->fi[src1] << 16);
			const u32 temp1 = (mips->fi[src1] & 0xFFFF0000);
			mips->fi[dest] = temp0;
			mips->fi[dest + 1] = temp1;
			inst++;
		}
		}
		{
		{
			const u32 dest = inst->dest;
			const u32 src1 = inst->src1;
			const u32 temp0 = (mips->fi[src1] << 16);
			const u32 temp1 = (mips->fi[src1] & 0xFFFF0000);
			mips->fi[dest] = temp0;
			mips->fi[dest + 1] = temp1;
			inst++;
		}
		}
		{
		{
			const u32 dest = inst->dest;
			const u32 src1 = inst->src1;
			const u32 temp0 = (mips->fi[src1] << 16);
			const u32 temp1 = (mips->fi[src1] & 0xFFFF0000);
			mips->fi[dest] = temp0;
			mips->fi[dest + 1] = temp1;
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::FAdd, IROp::FMul)
		{
			mips->f[inst->dest] = mips->f[inst->src1] + mips->f[inst->src2];
			inst++;
		}
		{
		{
			float a = mips->f[inst->src1];
			float b = mips->f[inst->src2];
			if ((b == 0.0f && my_isinf(a)) || (a == 0.0f && my_isinf(b))) {
				mips->fi[inst->dest] = 0x7fc00000;
			} else {
				mips->f[inst->dest] = a * b;
			}
		}
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoadFloat, IROp::LoadFloat, IROp::FCmp, IROp::FpCondToReg)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			switch (inst->dest) {
			case IRFpCompareMode::False:
				mips->fpcond = 0;
				break;
			case IRFpCompareMode::EitherUnordered:
			{
				float a = mips->f[inst->src1];
				float b = mips->f[inst->src2];
				mips->fpcond = !(a > b || a < b || a == b);
				break;
			}
			case IRFpCompareMode::EqualOrdered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2];
				break;
			case IRFpCompareMode::EqualUnordered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2] || my_isnan(mips->f[inst->src1]) || my_isnan(mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessEqualOrdered:
				mips->fpcond = mips->f[inst->src1] <= mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessEqualUnordered:
				mips->fpcond = !(mips->f[inst->src1] > mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessOrdered:
				mips->fpcond = mips->f[inst->src1] < mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessUnordered:
				mips->fpcond = !(mips->f[inst->src1] >= mips->f[inst->src2]);
				break;
			}
			inst++;
		}
		{
			mips->r[inst->dest] = mips->fpcond;
			IR_NEXT;
		}
		IR_FUSED(IROp::FAdd, IROp::LoadFloat)
		{
			mips->f[inst->dest] = mips->f[inst->src1] + mips->f[inst->src2];
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcOptAddConst, IROp::Slt, IROp::OptAddConst, IROp::ExitToConstIfNeq)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStore32x3, IROp::NWLoad32x3)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWLoad32x2, IROp::Mov)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfEq, IROp::Or)
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStoreFloatx2, IROp::NWStoreFloatx2, IROp::NWStoreFloatx2)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load16, IROp::ExitToConstIfEq)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::StoreFloat)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Sub, IROp::SarImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_ShlImm_Add_LoadFloat, IROp::FCmp)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			switch (inst->dest) {
			case IRFpCompareMode::False:
				mips->fpcond = 0;
				break;
			case IRFpCompareMode::EitherUnordered:
			{
				float a = mips->f[inst->src1];
				float b = mips->f[inst->src2];
				mips->fpcond = !(a > b || a < b || a == b);
				break;
			}
			case IRFpCompareMode::EqualOrdered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2];
				break;
			case IRFpCompareMode::EqualUnordered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2] || my_isnan(mips->f[inst->src1]) || my_isnan(mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessEqualOrdered:
				mips->fpcond = mips->f[inst->src1] <= mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessEqualUnordered:
				mips->fpcond = !(mips->f[inst->src1] > mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessOrdered:
				mips->fpcond = mips->f[inst->src1] < mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessUnordered:
				mips->fpcond = !(mips->f[inst->src1] >= mips->f[inst->src2]);
				break;
			}
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::NWG_Dc_SetConst_ExitIfEq)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Mov, IROp::OptAndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::LoadFloat, IROp::StoreFloat, IROp::OptFMovToGPRShr8)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			u32 temp;
			memcpy(&temp, &mips->f[inst->src1], 4);
			mips->r[inst->dest] = temp >> 8;
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWDcOptAddConst, IROp::NWG_ExitIfNeq_Load32)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Load32, IROp::NWDcExitIfNeq, IROp::NWG_Load32_Exit)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		}
		IR_FUSED(IROp::ExitToConstIfEq, IROp::NWDcSetConstx2, IROp::ExitToConstIfEq, IROp::NWDcSetConstx2)
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::SltU, IROp::Load16)
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32, IROp::NWStore32x3)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAndConst, IROp::ShrImm, IROp::OptAndConst)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::Store16)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			space.WriteUnchecked_U16(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::NWG_ExitIfNeq_Load32)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Load8, IROp::Mov)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcOptAddConst, IROp::Load32)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::FNeg, IROp::FNeg, IROp::FNeg, IROp::Vec4Slt)
		{
			mips->f[inst->dest] = -mips->f[inst->src1];
			inst++;
		}
		{
			mips->f[inst->dest] = -mips->f[inst->src1];
			inst++;
		}
		{
			mips->f[inst->dest] = -mips->f[inst->src1];
			inst++;
		}
		{
		{
			float result[4];
			for (int i = 0; i < 4; i++)
				result[i] = mips->f[inst->src1 + i] < mips->f[inst->src2 + i] ? 1.0f : 0.0f;
			memcpy(&mips->f[inst->dest], result, sizeof(result));
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Load32, IROp::SltConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Sub, IROp::OptAddConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Load16Ext, IROp::Add)
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::Slt, IROp::OptAddConst)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::Sub)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Load8, IROp::ShlImm)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32Right, IROp::NWStore32x3)
		{
		{
			u32 addr = mips->r[inst->src1] + inst->constant;
			u32 shift = (addr & 3) * 8;
			u32 mem = space.ReadUnchecked_U32(addr & 0xfffffffc);
			u32 destMask = 0xffffff00 << (24 - shift);
			mips->r[inst->dest] = (mips->r[inst->dest] & destMask) | (mem >> shift);
			inst++;
		}
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::OptAddConst, IROp::Load32)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstStore32, IROp::NWSetConstStore32, IROp::NWSetConstStore32)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcSetConstx2, IROp::NWG_ExitIfNeq_Load32)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWMovx2, IROp::Mov, IROp::NWSetConstExit)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::OptAddConst, IROp::Mov)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::LoadFloat, IROp::StoreFloat, IROp::OptFMovToGPRShr8, IROp::Or)
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			u32 temp;
			memcpy(&temp, &mips->f[inst->src1], 4);
			mips->r[inst->dest] = temp >> 8;
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::OptFMovToGPRShr8, IROp::Or, IROp::Store32, IROp::LoadFloat)
		{
		{
			u32 temp;
			memcpy(&temp, &mips->f[inst->src1], 4);
			mips->r[inst->dest] = temp >> 8;
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Or, IROp::Store32, IROp::LoadFloat, IROp::StoreFloat)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::StoreFloat, IROp::OptFMovToGPRShr8, IROp::Or, IROp::Store32)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			u32 temp;
			memcpy(&temp, &mips->f[inst->src1], 4);
			mips->r[inst->dest] = temp >> 8;
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_FMov_FMov, IROp::FNeg)
		{
		{
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
			{
			mips->f[inst->dest] = mips->f[inst->src1];
			}
			inst++;
		}
		}
		{
			mips->f[inst->dest] = -mips->f[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::MfLo, IROp::SltU)
		{
			mips->r[inst->dest] = mips->lo;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcSetConstx2, IROp::ExitToConstIfEq, IROp::NWDcSetConstx2)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::FMov, IROp::Mov)
		{
			mips->f[inst->dest] = mips->f[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::Or, IROp::ShrImm, IROp::Or)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Store32_Mov, IROp::NWStore32x2)
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
		}
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::StoreVec4, IROp::StoreVec4, IROp::StoreVec4)
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy((float *)space.GetPointerUnchecked(base), &mips->f[inst->dest], 4 * 4);
			inst++;
		}
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy((float *)space.GetPointerUnchecked(base), &mips->f[inst->dest], 4 * 4);
			inst++;
		}
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy((float *)space.GetPointerUnchecked(base), &mips->f[inst->dest], 4 * 4);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Store32, IROp::AddConst, IROp::NWStore32x2)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::FMul, IROp::FCmp)
		{
		{
			float a = mips->f[inst->src1];
			float b = mips->f[inst->src2];
			if ((b == 0.0f && my_isinf(a)) || (a == 0.0f && my_isinf(b))) {
				mips->fi[inst->dest] = 0x7fc00000;
			} else {
				mips->f[inst->dest] = a * b;
			}
		}
			inst++;
		}
		{
			switch (inst->dest) {
			case IRFpCompareMode::False:
				mips->fpcond = 0;
				break;
			case IRFpCompareMode::EitherUnordered:
			{
				float a = mips->f[inst->src1];
				float b = mips->f[inst->src2];
				mips->fpcond = !(a > b || a < b || a == b);
				break;
			}
			case IRFpCompareMode::EqualOrdered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2];
				break;
			case IRFpCompareMode::EqualUnordered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2] || my_isnan(mips->f[inst->src1]) || my_isnan(mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessEqualOrdered:
				mips->fpcond = mips->f[inst->src1] <= mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessEqualUnordered:
				mips->fpcond = !(mips->f[inst->src1] > mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessOrdered:
				mips->fpcond = mips->f[inst->src1] < mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessUnordered:
				mips->fpcond = !(mips->f[inst->src1] >= mips->f[inst->src2]);
				break;
			}
			IR_NEXT;
		}
		IR_FUSED(IROp::SarImm, IROp::Mov)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::Vec4VfpuMultiDot, IROp::StoreVec4, IROp::StoreVec4, IROp::StoreVec4)
		{
			vfpu_multi_dot(&mips->f[inst->dest], &mips->f[inst->src1], &mips->f[inst->src2], IRMULTIDOT_TERMS(inst->constant), (inst->constant & IRMULTIDOT_TRANSPOSED) != 0);
			if (const u32 skip = IRMULTIDOT_SKIP(inst->constant)) {
				for (int i = 0; i < 4; i++) {
					if (skip & (1 << i))
						mips->f[inst->dest + i] = 0.0f;
				}
			}
			inst++;
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy((float *)space.GetPointerUnchecked(base), &mips->f[inst->dest], 4 * 4);
			inst++;
		}
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy((float *)space.GetPointerUnchecked(base), &mips->f[inst->dest], 4 * 4);
			inst++;
		}
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy((float *)space.GetPointerUnchecked(base), &mips->f[inst->dest], 4 * 4);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::SltU, IROp::ExitToConstIfEq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Dc_OptAddConst_Store32, IROp::AddConst)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::NWG_ExitIfNeq_Load32, IROp::NWG_Load32_Load32_Load32_Load32)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::LoadVec4, IROp::Vec4VfpuMultiDot)
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy(&mips->f[inst->dest], space.GetPointerUnchecked(base), 4 * 4);
			inst++;
		}
		}
		{
			vfpu_multi_dot(&mips->f[inst->dest], &mips->f[inst->src1], &mips->f[inst->src2], IRMULTIDOT_TERMS(inst->constant), (inst->constant & IRMULTIDOT_TRANSPOSED) != 0);
			if (const u32 skip = IRMULTIDOT_SKIP(inst->constant)) {
				for (int i = 0; i < 4; i++) {
					if (skip & (1 << i))
						mips->f[inst->dest + i] = 0.0f;
				}
			}
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcOptAddConst, IROp::SltConst, IROp::OptAddConst, IROp::NWG_ExitIfNeq_Load32)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWG_Add_Load32, IROp::Mov)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::OptAndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::LoadVec4, IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot)
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy(&mips->f[inst->dest], space.GetPointerUnchecked(base), 4 * 4);
			inst++;
		}
		}
		{
			vfpu_multi_dot(&mips->f[inst->dest], &mips->f[inst->src1], &mips->f[inst->src2], IRMULTIDOT_TERMS(inst->constant), (inst->constant & IRMULTIDOT_TRANSPOSED) != 0);
			if (const u32 skip = IRMULTIDOT_SKIP(inst->constant)) {
				for (int i = 0; i < 4; i++) {
					if (skip & (1 << i))
						mips->f[inst->dest + i] = 0.0f;
				}
			}
			inst++;
		}
		{
			vfpu_multi_dot(&mips->f[inst->dest], &mips->f[inst->src1], &mips->f[inst->src2], IRMULTIDOT_TERMS(inst->constant), (inst->constant & IRMULTIDOT_TRANSPOSED) != 0);
			if (const u32 skip = IRMULTIDOT_SKIP(inst->constant)) {
				for (int i = 0; i < 4; i++) {
					if (skip & (1 << i))
						mips->f[inst->dest + i] = 0.0f;
				}
			}
			inst++;
		}
		{
			vfpu_multi_dot(&mips->f[inst->dest], &mips->f[inst->src1], &mips->f[inst->src2], IRMULTIDOT_TERMS(inst->constant), (inst->constant & IRMULTIDOT_TRANSPOSED) != 0);
			if (const u32 skip = IRMULTIDOT_SKIP(inst->constant)) {
				for (int i = 0; i < 4; i++) {
					if (skip & (1 << i))
						mips->f[inst->dest + i] = 0.0f;
				}
			}
			IR_NEXT;
		}
		IR_FUSED(IROp::Load8, IROp::NWG_ExitIfNeq_Load32, IROp::ExitToConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::OptAddConst, IROp::SetConst)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::OptAndConst)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Add, IROp::ShlImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWLoad32x3, IROp::OptAddConst, IROp::NWJrRa)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::Mov, IROp::ShrImm, IROp::OptAndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::NWSetConstExitIfNeq)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfLtZ, IROp::NWDcExitIfNeq)
		{
			if ((s32)mips->r[inst->src1] < 0)
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Dc_Load32_Load32, IROp::NWLoad32x3)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::FCmp, IROp::FpCondToReg, IROp::LoadFloat)
		{
			switch (inst->dest) {
			case IRFpCompareMode::False:
				mips->fpcond = 0;
				break;
			case IRFpCompareMode::EitherUnordered:
			{
				float a = mips->f[inst->src1];
				float b = mips->f[inst->src2];
				mips->fpcond = !(a > b || a < b || a == b);
				break;
			}
			case IRFpCompareMode::EqualOrdered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2];
				break;
			case IRFpCompareMode::EqualUnordered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2] || my_isnan(mips->f[inst->src1]) || my_isnan(mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessEqualOrdered:
				mips->fpcond = mips->f[inst->src1] <= mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessEqualUnordered:
				mips->fpcond = !(mips->f[inst->src1] > mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessOrdered:
				mips->fpcond = mips->f[inst->src1] < mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessUnordered:
				mips->fpcond = !(mips->f[inst->src1] >= mips->f[inst->src2]);
				break;
			}
			inst++;
		}
		{
			mips->r[inst->dest] = mips->fpcond;
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::SltConst, IROp::OptAddConst, IROp::NWG_ExitIfNeq_Load32)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::StoreFloat, IROp::LoadFloat, IROp::StoreFloat)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstExitIfEq, IROp::Load32, IROp::AddConst)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::OrConst, IROp::OrConst)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::Store32, IROp::AddConst, IROp::NWStore32x2)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStore32x2, IROp::AndConst)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::ShrImm, IROp::AndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Dc_OptAddConst_Store32, IROp::Store32)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::LoadFloat, IROp::SetConstF)
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			memcpy(&mips->f[inst->dest], &inst->constant, 4);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::ShlImm)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcOptAddConst, IROp::Mov)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::And, IROp::ExitToConstIfNeq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & mips->r[inst->src2];
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::SetConstF, IROp::StoreFloat)
		{
			memcpy(&mips->f[inst->dest], &inst->constant, 4);
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Slt, IROp::NWDcSetConstx2)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAndConst, IROp::OrConst)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_ExitIfNeq_Load32, IROp::Store32)
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32x2, IROp::OptAddConst)
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::StoreFloat, IROp::SetConstF)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			memcpy(&mips->f[inst->dest], &inst->constant, 4);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcExitIfEq, IROp::Load16)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32AddConst)
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::FSub, IROp::FMul)
		{
			mips->f[inst->dest] = mips->f[inst->src1] - mips->f[inst->src2];
			inst++;
		}
		{
		{
			float a = mips->f[inst->src1];
			float b = mips->f[inst->src2];
			if ((b == 0.0f && my_isinf(a)) || (a == 0.0f && my_isinf(b))) {
				mips->fi[inst->dest] = 0x7fc00000;
			} else {
				mips->f[inst->dest] = a * b;
			}
		}
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStore32x3, IROp::Mov)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::Vec4VfpuMultiDot, IROp::StoreVec4)
		{
			vfpu_multi_dot(&mips->f[inst->dest], &mips->f[inst->src1], &mips->f[inst->src2], IRMULTIDOT_TERMS(inst->constant), (inst->constant & IRMULTIDOT_TRANSPOSED) != 0);
			if (const u32 skip = IRMULTIDOT_SKIP(inst->constant)) {
				for (int i = 0; i < 4; i++) {
					if (skip & (1 << i))
						mips->f[inst->dest + i] = 0.0f;
				}
			}
			inst++;
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy((float *)space.GetPointerUnchecked(base), &mips->f[inst->dest], 4 * 4);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWDcLoadFloat, IROp::LoadFloat, IROp::FCmp)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			switch (inst->dest) {
			case IRFpCompareMode::False:
				mips->fpcond = 0;
				break;
			case IRFpCompareMode::EitherUnordered:
			{
				float a = mips->f[inst->src1];
				float b = mips->f[inst->src2];
				mips->fpcond = !(a > b || a < b || a == b);
				break;
			}
			case IRFpCompareMode::EqualOrdered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2];
				break;
			case IRFpCompareMode::EqualUnordered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2] || my_isnan(mips->f[inst->src1]) || my_isnan(mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessEqualOrdered:
				mips->fpcond = mips->f[inst->src1] <= mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessEqualUnordered:
				mips->fpcond = !(mips->f[inst->src1] > mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessOrdered:
				mips->fpcond = mips->f[inst->src1] < mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessUnordered:
				mips->fpcond = !(mips->f[inst->src1] >= mips->f[inst->src2]);
				break;
			}
			IR_NEXT;
		}
		IR_FUSED(IROp::Store8, IROp::Store8, IROp::Store8)
		{
			space.WriteUnchecked_U8(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U8(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U8(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::SltConst, IROp::ExitToConst)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			inst++;
		}
		{
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::Load32, IROp::Store32, IROp::AddConst, IROp::Store32)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::AddConst, IROp::Store32)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::NWStore32x2, IROp::Load32)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::LoadVec4, IROp::LoadVec4, IROp::LoadVec4, IROp::Vec4VfpuMultiDot)
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy(&mips->f[inst->dest], space.GetPointerUnchecked(base), 4 * 4);
			inst++;
		}
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy(&mips->f[inst->dest], space.GetPointerUnchecked(base), 4 * 4);
			inst++;
		}
		}
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy(&mips->f[inst->dest], space.GetPointerUnchecked(base), 4 * 4);
			inst++;
		}
		}
		{
			vfpu_multi_dot(&mips->f[inst->dest], &mips->f[inst->src1], &mips->f[inst->src2], IRMULTIDOT_TERMS(inst->constant), (inst->constant & IRMULTIDOT_TRANSPOSED) != 0);
			if (const u32 skip = IRMULTIDOT_SKIP(inst->constant)) {
				for (int i = 0; i < 4; i++) {
					if (skip & (1 << i))
						mips->f[inst->dest + i] = 0.0f;
				}
			}
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAndConst, IROp::NWG_ExitIfNeq_Load32)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWLoad32x2, IROp::NWG_OptAddConst_Store32)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::SltUConst, IROp::Load32)
		{
			mips->r[inst->dest] = mips->r[inst->src1] < inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcMov, IROp::NWLoad32x2)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoadFloat, IROp::FCmp, IROp::FpCondToReg, IROp::LoadFloat)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			switch (inst->dest) {
			case IRFpCompareMode::False:
				mips->fpcond = 0;
				break;
			case IRFpCompareMode::EitherUnordered:
			{
				float a = mips->f[inst->src1];
				float b = mips->f[inst->src2];
				mips->fpcond = !(a > b || a < b || a == b);
				break;
			}
			case IRFpCompareMode::EqualOrdered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2];
				break;
			case IRFpCompareMode::EqualUnordered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2] || my_isnan(mips->f[inst->src1]) || my_isnan(mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessEqualOrdered:
				mips->fpcond = mips->f[inst->src1] <= mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessEqualUnordered:
				mips->fpcond = !(mips->f[inst->src1] > mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessOrdered:
				mips->fpcond = mips->f[inst->src1] < mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessUnordered:
				mips->fpcond = !(mips->f[inst->src1] >= mips->f[inst->src2]);
				break;
			}
			inst++;
		}
		{
			mips->r[inst->dest] = mips->fpcond;
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWLoad32x2, IROp::OptAddConst, IROp::NWJrRa)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::ShrImm, IROp::Or, IROp::OptAndConst, IROp::And)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::ShrImm, IROp::OptAndConst, IROp::OptAndConst, IROp::Or)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::OrConst, IROp::NWSetConstx2, IROp::NWSetConstExitIfEq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::Or, IROp::OptAddConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::LoadFloat)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::Store32, IROp::AddConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::FNeg, IROp::FNeg, IROp::FNeg)
		{
			mips->f[inst->dest] = -mips->f[inst->src1];
			inst++;
		}
		{
			mips->f[inst->dest] = -mips->f[inst->src1];
			inst++;
		}
		{
			mips->f[inst->dest] = -mips->f[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::OrConst, IROp::OrConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::ShrImm, IROp::Load32)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32, IROp::NWStore32x3)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Sub, IROp::SltU, IROp::Sub, IROp::Sub)
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfEq, IROp::NWDcSetConstx2, IROp::ExitToConstIfEq)
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::NWStore32x2, IROp::NWDcExitIfEq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_ShlImm_Add, IROp::Mov)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::Store8, IROp::StoreFloat)
		{
			space.WriteUnchecked_U8(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::AddConst, IROp::Store32)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Add, IROp::SltConst, IROp::Store32)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OrConst, IROp::NWSetConstx2, IROp::NWSetConstExitIfEq, IROp::Load32)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Store8, IROp::OptAndConst)
		{
			space.WriteUnchecked_U8(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStore32Load32, IROp::ShlImm, IROp::ShlImm, IROp::Sub)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::ShrImm, IROp::OptAndConst, IROp::Store32, IROp::OptAndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Vec4VfpuMultiDot, IROp::OptAddConst)
		{
			vfpu_multi_dot(&mips->f[inst->dest], &mips->f[inst->src1], &mips->f[inst->src2], IRMULTIDOT_TERMS(inst->constant), (inst->constant & IRMULTIDOT_TRANSPOSED) != 0);
			if (const u32 skip = IRMULTIDOT_SKIP(inst->constant)) {
				for (int i = 0; i < 4; i++) {
					if (skip & (1 << i))
						mips->f[inst->dest + i] = 0.0f;
				}
			}
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::LoadFloat)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::LoadFloat, IROp::StoreFloat, IROp::LoadFloat)
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::Or)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfEq, IROp::Load8, IROp::NWDcSetConst, IROp::ExitToConstIfNeq)
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::AndConst, IROp::OrConst, IROp::ShrImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::ShrImm, IROp::ShrImm, IROp::OptAndConst, IROp::OptAndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot)
		{
			vfpu_multi_dot(&mips->f[inst->dest], &mips->f[inst->src1], &mips->f[inst->src2], IRMULTIDOT_TERMS(inst->constant), (inst->constant & IRMULTIDOT_TRANSPOSED) != 0);
			if (const u32 skip = IRMULTIDOT_SKIP(inst->constant)) {
				for (int i = 0; i < 4; i++) {
					if (skip & (1 << i))
						mips->f[inst->dest + i] = 0.0f;
				}
			}
			inst++;
		}
		{
			vfpu_multi_dot(&mips->f[inst->dest], &mips->f[inst->src1], &mips->f[inst->src2], IRMULTIDOT_TERMS(inst->constant), (inst->constant & IRMULTIDOT_TRANSPOSED) != 0);
			if (const u32 skip = IRMULTIDOT_SKIP(inst->constant)) {
				for (int i = 0; i < 4; i++) {
					if (skip & (1 << i))
						mips->f[inst->dest + i] = 0.0f;
				}
			}
			inst++;
		}
		{
			vfpu_multi_dot(&mips->f[inst->dest], &mips->f[inst->src1], &mips->f[inst->src2], IRMULTIDOT_TERMS(inst->constant), (inst->constant & IRMULTIDOT_TRANSPOSED) != 0);
			if (const u32 skip = IRMULTIDOT_SKIP(inst->constant)) {
				for (int i = 0; i < 4; i++) {
					if (skip & (1 << i))
						mips->f[inst->dest + i] = 0.0f;
				}
			}
			IR_NEXT;
		}
		IR_FUSED(IROp::OrConst, IROp::OrConst, IROp::OrConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Load16, IROp::ExitToConstIfNeq)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::StoreFloat, IROp::OptFMovToGPRShr8)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			u32 temp;
			memcpy(&temp, &mips->f[inst->src1], 4);
			mips->r[inst->dest] = temp >> 8;
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWDcMov, IROp::NWSetConstx2)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfNeq, IROp::Sub, IROp::SltU, IROp::Sub)
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Or, IROp::ShlImm, IROp::NWMovx2)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::Load8, IROp::NWDcSetConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::SltConst, IROp::NWSetConstx2)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstx2, IROp::ExitToConstIfLeZ)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			if ((s32)mips->r[inst->src1] <= 0)
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcSetConst, IROp::ExitToConstIfNeq, IROp::OptAddConst, IROp::ExitToConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			IR_EXIT_CONST(inst->constant);
		}
		IR_FUSED(IROp::Store32, IROp::NWSetConstx2)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::NWLoad32AddConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstx2, IROp::NWG_ExitIfNeq_Load32, IROp::Load32)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ShrImm, IROp::Mult, IROp::MfLo)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
		{
			s64 result = (s64)(s32)mips->r[inst->src1] * (s64)(s32)mips->r[inst->src2];
			memcpy(&mips->lo, &result, 8);
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->lo;
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAndConst, IROp::NWG_Store32_Mov)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::SarImm, IROp::ExitToConstIfEq)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::LoadVec4, IROp::FMovToGPR)
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy(&mips->f[inst->dest], space.GetPointerUnchecked(base), 4 * 4);
			inst++;
		}
		}
		{
			memcpy(&mips->r[inst->dest], &mips->f[inst->src1], 4);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Add_Store32, IROp::Mov)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAndConst, IROp::And)
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::ShrImm, IROp::OptAndConst, IROp::OptAndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Store32_Mov, IROp::AndConst)
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStore32Load32, IROp::Sub)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWSetConstx2, IROp::NWSetConstExitIfEq, IROp::Load32)
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_OptAddConst_Store32, IROp::NWG_OptAddConst_Store32)
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::SltUConst, IROp::NWG_Store32_Mov)
		{
			mips->r[inst->dest] = mips->r[inst->src1] < inst->constant;
			inst++;
		}
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::StoreFloat, IROp::NWG_Store32_Mov)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::AddConst, IROp::NWDcSetConstx2)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot)
		{
			vfpu_multi_dot(&mips->f[inst->dest], &mips->f[inst->src1], &mips->f[inst->src2], IRMULTIDOT_TERMS(inst->constant), (inst->constant & IRMULTIDOT_TRANSPOSED) != 0);
			if (const u32 skip = IRMULTIDOT_SKIP(inst->constant)) {
				for (int i = 0; i < 4; i++) {
					if (skip & (1 << i))
						mips->f[inst->dest + i] = 0.0f;
				}
			}
			inst++;
		}
		{
			vfpu_multi_dot(&mips->f[inst->dest], &mips->f[inst->src1], &mips->f[inst->src2], IRMULTIDOT_TERMS(inst->constant), (inst->constant & IRMULTIDOT_TRANSPOSED) != 0);
			if (const u32 skip = IRMULTIDOT_SKIP(inst->constant)) {
				for (int i = 0; i < 4; i++) {
					if (skip & (1 << i))
						mips->f[inst->dest + i] = 0.0f;
				}
			}
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcOptAddConst, IROp::ShlImm, IROp::ExitToConstIfNeq)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::ShrImm, IROp::OptAndConst, IROp::Store32)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_ShlImm_Add_Load32, IROp::NWG_Add_Store32)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Or, IROp::Store8)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			space.WriteUnchecked_U8(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStore32Load32, IROp::ShrImm, IROp::OptOrConst)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] |= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Load8, IROp::NWDcSetConst, IROp::ExitToConstIfNeq, IROp::OptAddConst)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U8(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::ExitToConstIfEq, IROp::SltU)
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_ExitIfEq_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32AddConst)
		{
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32x2, IROp::OptAddConst)
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::OptAddConst, IROp::Load32, IROp::AndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Sub, IROp::Slt)
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::NWSetConstx2, IROp::NWG_ExitIfNeq_Load32)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Add, IROp::Mult, IROp::MfLo)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
		{
			s64 result = (s64)(s32)mips->r[inst->src1] * (s64)(s32)mips->r[inst->src2];
			memcpy(&mips->lo, &result, 8);
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->lo;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStore32Load32, IROp::NWStore32Load32, IROp::NWStore32Load32)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::MfLo, IROp::Sub)
		{
			mips->r[inst->dest] = mips->lo;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::OptFCvtSWFromGPR, IROp::FCmp)
		{
			mips->f[inst->dest] = (float)(int)mips->r[inst->src1];
			inst++;
		}
		{
			switch (inst->dest) {
			case IRFpCompareMode::False:
				mips->fpcond = 0;
				break;
			case IRFpCompareMode::EitherUnordered:
			{
				float a = mips->f[inst->src1];
				float b = mips->f[inst->src2];
				mips->fpcond = !(a > b || a < b || a == b);
				break;
			}
			case IRFpCompareMode::EqualOrdered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2];
				break;
			case IRFpCompareMode::EqualUnordered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2] || my_isnan(mips->f[inst->src1]) || my_isnan(mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessEqualOrdered:
				mips->fpcond = mips->f[inst->src1] <= mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessEqualUnordered:
				mips->fpcond = !(mips->f[inst->src1] > mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessOrdered:
				mips->fpcond = mips->f[inst->src1] < mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessUnordered:
				mips->fpcond = !(mips->f[inst->src1] >= mips->f[inst->src2]);
				break;
			}
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_ExitIfNeq_Load32, IROp::Load32, IROp::NWDcExitIfNeq)
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_OptAddConst_Store32, IROp::NWStore32x2, IROp::ExitToConstIfNeq)
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Load16Ext, IROp::Store32, IROp::Load16Ext, IROp::Store32)
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStore32x2, IROp::Load32, IROp::Store32)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::OptAddConst, IROp::NWG_ExitIfNeq_Load32, IROp::NWLoad32x3, IROp::OptAddConst)
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Mult, IROp::MfLo, IROp::Add)
		{
		{
			s64 result = (s64)(s32)mips->r[inst->src1] * (s64)(s32)mips->r[inst->src2];
			memcpy(&mips->lo, &result, 8);
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->lo;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::MfLo, IROp::NWLoad32x2)
		{
			mips->r[inst->dest] = mips->lo;
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ShrImm, IROp::NWSetConstExitIfEq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::FCmp, IROp::FpCondToReg, IROp::SetConst)
		{
			switch (inst->dest) {
			case IRFpCompareMode::False:
				mips->fpcond = 0;
				break;
			case IRFpCompareMode::EitherUnordered:
			{
				float a = mips->f[inst->src1];
				float b = mips->f[inst->src2];
				mips->fpcond = !(a > b || a < b || a == b);
				break;
			}
			case IRFpCompareMode::EqualOrdered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2];
				break;
			case IRFpCompareMode::EqualUnordered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2] || my_isnan(mips->f[inst->src1]) || my_isnan(mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessEqualOrdered:
				mips->fpcond = mips->f[inst->src1] <= mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessEqualUnordered:
				mips->fpcond = !(mips->f[inst->src1] > mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessOrdered:
				mips->fpcond = mips->f[inst->src1] < mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessUnordered:
				mips->fpcond = !(mips->f[inst->src1] >= mips->f[inst->src2]);
				break;
			}
			inst++;
		}
		{
			mips->r[inst->dest] = mips->fpcond;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Slt, IROp::Store32, IROp::NWDcExitIfEq)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::SltConst, IROp::OptAddConst, IROp::NWG_ExitIfNeq_Load32, IROp::NWLoad32x3)
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStoreFloatx2, IROp::StoreFloat, IROp::SetConstF, IROp::StoreFloat)
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			memcpy(&mips->f[inst->dest], &inst->constant, 4);
			inst++;
		}
		{
			space.WriteUnchecked_Float(mips->f[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Sub, IROp::ExitToConstIfGeZ)
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
			if ((s32)mips->r[inst->src1] >= 0)
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::Load16Ext, IROp::NWStore32Load32, IROp::Sub)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Sub, IROp::NWG_ShlImm_Add, IROp::ShlImm, IROp::AddConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::LoadVec4, IROp::FMovToGPR, IROp::FMovToGPR, IROp::FRecip)
		{
		{
			u32 base = mips->r[inst->src1] + inst->constant;
			memcpy(&mips->f[inst->dest], space.GetPointerUnchecked(base), 4 * 4);
			inst++;
		}
		}
		{
			memcpy(&mips->r[inst->dest], &mips->f[inst->src1], 4);
			inst++;
		}
		{
			memcpy(&mips->r[inst->dest], &mips->f[inst->src1], 4);
			inst++;
		}
		{
			mips->f[inst->dest] = vfpu_rcp(mips->f[inst->src1]);
			IR_NEXT;
		}
		IR_FUSED(IROp::Vec4Shuffle, IROp::Vec4Sge)
		{
		{
			float temp[4];
			for (u32 i = 0; i < 4; i++)
				temp[i] = mips->f[(u32)inst->src1 + (u32)Vec4ShuffleLane(inst->src2, i)];
			const u32 dest = inst->dest;
			for (u32 i = 0; i < 4; i++)
				mips->f[dest + i] = temp[i];
			inst++;
		}
		}
		{
		{
			float result[4];
			for (int i = 0; i < 4; i++)
				result[i] = mips->f[inst->src1 + i] >= mips->f[inst->src2 + i] ? 1.0f : 0.0f;
			memcpy(&mips->f[inst->dest], result, sizeof(result));
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Vec4Slt, IROp::Vec4Pack31To8, IROp::Vec4Pack31To8, IROp::FMovToGPR)
		{
		{
			float result[4];
			for (int i = 0; i < 4; i++)
				result[i] = mips->f[inst->src1 + i] < mips->f[inst->src2 + i] ? 1.0f : 0.0f;
			memcpy(&mips->f[inst->dest], result, sizeof(result));
			inst++;
		}
		}
		{
		{
#if PPSSPP_ARCH(SSE2)
			__m128i src = _mm_loadu_si128((__m128i *) & mips->fi[inst->src1]);
			src = _mm_srai_epi32(src, 23);
			src = _mm_packs_epi32(src, src);
			src = _mm_packus_epi16(src, src);
			mips->fi[inst->dest] = (u32)_mm_cvtsi128_si32(src);
#elif PPSSPP_ARCH(ARM_NEON)
			int32x4_t value = vmaxq_s32(vld1q_s32((const int32_t *)&mips->fi[inst->src1]), vdupq_n_s32(0));
			uint32x4_t shifted = vshlq_n_u32(vreinterpretq_u32_s32(value), 1);
			uint16x4_t halved = vshrn_n_u32(shifted, 16);
			uint8x8_t halvedAgain = vshrn_n_u16(vcombine_u16(halved, vdup_n_u16(0)), 8);
			mips->fi[inst->dest] = vget_lane_u32(vreinterpret_u32_u8(halvedAgain), 0);
#else
			u32 val = 0;
			for (int i = 0; i < 4; i++) {
				const u32 lane = mips->fi[(u32)inst->src1 + i];
				if ((s32)lane > 0)
					val |= ((lane >> 23) & 0xFF) << (8 * i);
			}
			mips->fi[(u32)inst->dest] = val;
#endif
			inst++;
		}
		}
		{
		{
#if PPSSPP_ARCH(SSE2)
			__m128i src = _mm_loadu_si128((__m128i *) & mips->fi[inst->src1]);
			src = _mm_srai_epi32(src, 23);
			src = _mm_packs_epi32(src, src);
			src = _mm_packus_epi16(src, src);
			mips->fi[inst->dest] = (u32)_mm_cvtsi128_si32(src);
#elif PPSSPP_ARCH(ARM_NEON)
			int32x4_t value = vmaxq_s32(vld1q_s32((const int32_t *)&mips->fi[inst->src1]), vdupq_n_s32(0));
			uint32x4_t shifted = vshlq_n_u32(vreinterpretq_u32_s32(value), 1);
			uint16x4_t halved = vshrn_n_u32(shifted, 16);
			uint8x8_t halvedAgain = vshrn_n_u16(vcombine_u16(halved, vdup_n_u16(0)), 8);
			mips->fi[inst->dest] = vget_lane_u32(vreinterpret_u32_u8(halvedAgain), 0);
#else
			u32 val = 0;
			for (int i = 0; i < 4; i++) {
				const u32 lane = mips->fi[(u32)inst->src1 + i];
				if ((s32)lane > 0)
					val |= ((lane >> 23) & 0xFF) << (8 * i);
			}
			mips->fi[(u32)inst->dest] = val;
#endif
			inst++;
		}
		}
		{
			memcpy(&mips->r[inst->dest], &mips->f[inst->src1], 4);
			IR_NEXT;
		}
		IR_FUSED(IROp::Or, IROp::ShrImm, IROp::Or, IROp::OptAndConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::FNeg, IROp::FNeg, IROp::FNeg, IROp::FNeg)
		{
			mips->f[inst->dest] = -mips->f[inst->src1];
			inst++;
		}
		{
			mips->f[inst->dest] = -mips->f[inst->src1];
			inst++;
		}
		{
			mips->f[inst->dest] = -mips->f[inst->src1];
			inst++;
		}
		{
			mips->f[inst->dest] = -mips->f[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::Load32, IROp::ShlImm, IROp::Or)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::ShrImm, IROp::ShlImm, IROp::Or, IROp::ShrImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::Store32, IROp::Load16Ext, IROp::Store32)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Store32_Mov, IROp::AndConst, IROp::SetConst, IROp::ExitToReg)
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
			IR_EXIT_REG(mips->r[inst->src1]);
		}
		IR_FUSED(IROp::FAdd, IROp::AndConst)
		{
			mips->f[inst->dest] = mips->f[inst->src1] + mips->f[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::Mov, IROp::Load32, IROp::OptAndConst, IROp::ShrImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::Load16Ext, IROp::Store32, IROp::Load16Ext)
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			IR_NEXT;
		}
		IR_FUSED(IROp::ShrImm, IROp::ShlImm, IROp::Or)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Load16Ext, IROp::NWStore32Load32)
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::ShlImm, IROp::Sub, IROp::Add, IROp::AddConst)
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::ShrImm, IROp::AndConst, IROp::Or)
		{
			mips->r[inst->dest] = mips->r[inst->src1] >> (int)inst->src2;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] & inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] | mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::SltU, IROp::SarImm)
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] >> (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::FCvtSW, IROp::FCmp)
		{
			mips->f[inst->dest] = (float)mips->fs[inst->src1];
			inst++;
		}
		{
			switch (inst->dest) {
			case IRFpCompareMode::False:
				mips->fpcond = 0;
				break;
			case IRFpCompareMode::EitherUnordered:
			{
				float a = mips->f[inst->src1];
				float b = mips->f[inst->src2];
				mips->fpcond = !(a > b || a < b || a == b);
				break;
			}
			case IRFpCompareMode::EqualOrdered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2];
				break;
			case IRFpCompareMode::EqualUnordered:
				mips->fpcond = mips->f[inst->src1] == mips->f[inst->src2] || my_isnan(mips->f[inst->src1]) || my_isnan(mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessEqualOrdered:
				mips->fpcond = mips->f[inst->src1] <= mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessEqualUnordered:
				mips->fpcond = !(mips->f[inst->src1] > mips->f[inst->src2]);
				break;
			case IRFpCompareMode::LessOrdered:
				mips->fpcond = mips->f[inst->src1] < mips->f[inst->src2];
				break;
			case IRFpCompareMode::LessUnordered:
				mips->fpcond = !(mips->f[inst->src1] >= mips->f[inst->src2]);
				break;
			}
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcMov, IROp::NWMovx2, IROp::Mov)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_ExitIfNeq_Load32, IROp::NWLoad32x3, IROp::OptAddConst)
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWStore32Load32, IROp::ShlImm)
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			IR_NEXT;
		}
		IR_FUSED(IROp::MfLo, IROp::NWLoad32x2, IROp::Sub, IROp::Mult)
		{
			mips->r[inst->dest] = mips->lo;
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
		{
			s64 result = (s64)(s32)mips->r[inst->src1] * (s64)(s32)mips->r[inst->src2];
			memcpy(&mips->lo, &result, 8);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Load16Ext, IROp::Store32, IROp::Load16Ext, IROp::NWG_ShlImm_Add)
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			inst++;
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::MfLo, IROp::Add, IROp::Mult, IROp::MfLo)
		{
			mips->r[inst->dest] = mips->lo;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
		{
			s64 result = (s64)(s32)mips->r[inst->src1] * (s64)(s32)mips->r[inst->src2];
			memcpy(&mips->lo, &result, 8);
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->lo;
			IR_NEXT;
		}
		IR_FUSED(IROp::Add, IROp::Mult, IROp::MfLo, IROp::Sub)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			inst++;
		}
		{
		{
			s64 result = (s64)(s32)mips->r[inst->src1] * (s64)(s32)mips->r[inst->src2];
			memcpy(&mips->lo, &result, 8);
			inst++;
		}
		}
		{
			mips->r[inst->dest] = mips->lo;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			IR_NEXT;
		}
		IR_FUSED(IROp::Load16Ext, IROp::NWStore32Load32, IROp::Sub, IROp::Mult)
		{
			mips->r[inst->dest] = SignExtend16ToU32(space.ReadUnchecked_U16(mips->r[inst->src1] + inst->constant));
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] - mips->r[inst->src2];
			inst++;
		}
		{
		{
			s64 result = (s64)(s32)mips->r[inst->src1] * (s64)(s32)mips->r[inst->src2];
			memcpy(&mips->lo, &result, 8);
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWLoad32x2, IROp::NWG_Store32_OptAddConst, IROp::NWG_OptAddConst_Store32)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::Load32, IROp::NWSetConstx2, IROp::NWG_ExitIfNeq_Load32, IROp::Load32)
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			inst++;
		}
		{
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcOptAddConst, IROp::NWMovx2, IROp::Store32, IROp::NWSetConstx2)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
			mips->r[inst->dest] = mips->r[inst->src1];
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = inst->constant;
			inst++;
			mips->r[inst->dest] = inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::AddConst, IROp::NWStore32x2, IROp::Load32, IROp::Store32)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWDcLoad32, IROp::SltU, IROp::XorConst)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] ^ inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::SltU, IROp::XorConst, IROp::ExitToConstIfEq)
		{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] ^ inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_Store32_OptAddConst, IROp::NWG_Store32_OptAddConst)
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
		}
		}
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWG_OptAddConst_Store32, IROp::NWStore32x2, IROp::OptAddConst, IROp::ExitToConstIfNeq)
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] += inst->constant;
			inst++;
		}
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_ShlImm_Add_Load32, IROp::NWG_OptAddConst_Store32)
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] << (int)inst->src2;
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::NWG_Dc_OptAddConst_Store32, IROp::Store32, IROp::AddConst, IROp::OptAndConst)
		{
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] += inst->constant;
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			inst++;
		}
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			IR_NEXT;
		}
		IR_FUSED(IROp::NWG_ExitIfEq_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32)
		{
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
		IR_FUSED(IROp::AddConst, IROp::OptAndConst, IROp::NWG_Store32_Mov, IROp::NWG_Mov_Store32)
		{
			mips->r[inst->dest] = mips->r[inst->src1] + inst->constant;
			inst++;
		}
		{
			mips->r[inst->dest] &= inst->constant;
			inst++;
		}
		{
		{
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
		}
		}
		{
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			{
			space.WriteUnchecked_U32(mips->r[inst->src3], mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		}
#endif

#if defined(NW_IR_PAIRS_TABLE)
	{ { IROp::FCmp, IROp::FpCondToReg }, 2, &ThreadedFused<IROp::FCmp, IROp::FpCondToReg> },
	{ { IROp::LoadVec4, IROp::LoadVec4 }, 2, &ThreadedFused<IROp::LoadVec4, IROp::LoadVec4> },
	{ { IROp::NWDcExitIfNeq, IROp::NWG_Load32_Exit }, 2, &ThreadedFused<IROp::NWDcExitIfNeq, IROp::NWG_Load32_Exit> },
	{ { IROp::ShlImm, IROp::Or }, 2, &ThreadedFused<IROp::ShlImm, IROp::Or> },
	{ { IROp::Store32, IROp::AddConst }, 2, &ThreadedFused<IROp::Store32, IROp::AddConst> },
	{ { IROp::Downcount, IROp::AndConst }, 2, &ThreadedFused<IROp::Downcount, IROp::AndConst> },
	{ { IROp::AndConst, IROp::NWDcSetConst }, 2, &ThreadedFused<IROp::AndConst, IROp::NWDcSetConst> },
	{ { IROp::OptAddConst, IROp::ExitToConstIfNeq }, 2, &ThreadedFused<IROp::OptAddConst, IROp::ExitToConstIfNeq> },
	{ { IROp::Vec4VfpuMultiDot, IROp::NWG_FMov_FMov_FMov_FMov }, 2, &ThreadedFused<IROp::Vec4VfpuMultiDot, IROp::NWG_FMov_FMov_FMov_FMov> },
	{ { IROp::OptAddConst, IROp::OptAddConst }, 2, &ThreadedFused<IROp::OptAddConst, IROp::OptAddConst> },
	{ { IROp::NWDcSetConst, IROp::ExitToConstIfNeq }, 2, &ThreadedFused<IROp::NWDcSetConst, IROp::ExitToConstIfNeq> },
	{ { IROp::NWDcSetConst, IROp::ExitToReg }, 2, &ThreadedFused<IROp::NWDcSetConst, IROp::ExitToReg> },
	{ { IROp::AddConst, IROp::Store32 }, 2, &ThreadedFused<IROp::AddConst, IROp::Store32> },
	{ { IROp::StoreVec4, IROp::StoreVec4 }, 2, &ThreadedFused<IROp::StoreVec4, IROp::StoreVec4> },
	{ { IROp::OptAddConst, IROp::ExitToConst }, 2, &ThreadedFused<IROp::OptAddConst, IROp::ExitToConst> },
	{ { IROp::NWDcSetConstx2, IROp::ExitToConstIfEq }, 2, &ThreadedFused<IROp::NWDcSetConstx2, IROp::ExitToConstIfEq> },
	{ { IROp::AddConst, IROp::AddConst }, 2, &ThreadedFused<IROp::AddConst, IROp::AddConst> },
	{ { IROp::OptAddConst, IROp::NWJrRa }, 2, &ThreadedFused<IROp::OptAddConst, IROp::NWJrRa> },
	{ { IROp::ShrImm, IROp::AndConst }, 2, &ThreadedFused<IROp::ShrImm, IROp::AndConst> },
	{ { IROp::NWG_FMov_FMov_FMov_FMov, IROp::Vec4VfpuMultiDot }, 2, &ThreadedFused<IROp::NWG_FMov_FMov_FMov_FMov, IROp::Vec4VfpuMultiDot> },
	{ { IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32 }, 2, &ThreadedFused<IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32> },
	{ { IROp::Mov, IROp::NWSetConstExit }, 2, &ThreadedFused<IROp::Mov, IROp::NWSetConstExit> },
	{ { IROp::NWStoreFloatx2, IROp::NWStoreFloatx2 }, 2, &ThreadedFused<IROp::NWStoreFloatx2, IROp::NWStoreFloatx2> },
	{ { IROp::AddConst, IROp::NWStore32x2 }, 2, &ThreadedFused<IROp::AddConst, IROp::NWStore32x2> },
	{ { IROp::Mult, IROp::MfLo }, 2, &ThreadedFused<IROp::Mult, IROp::MfLo> },
	{ { IROp::Store16, IROp::Store16 }, 2, &ThreadedFused<IROp::Store16, IROp::Store16> },
	{ { IROp::Or, IROp::ShrImm }, 2, &ThreadedFused<IROp::Or, IROp::ShrImm> },
	{ { IROp::ShrImm, IROp::OptAndConst }, 2, &ThreadedFused<IROp::ShrImm, IROp::OptAndConst> },
	{ { IROp::OrConst, IROp::OrConst }, 2, &ThreadedFused<IROp::OrConst, IROp::OrConst> },
	{ { IROp::NWG_OptAddConst_Store32, IROp::NWStore32x2 }, 2, &ThreadedFused<IROp::NWG_OptAddConst_Store32, IROp::NWStore32x2> },
	{ { IROp::Mov, IROp::NWG_Dc_SetConst_Exit }, 2, &ThreadedFused<IROp::Mov, IROp::NWG_Dc_SetConst_Exit> },
	{ { IROp::LoadFloat, IROp::StoreFloat }, 2, &ThreadedFused<IROp::LoadFloat, IROp::StoreFloat> },
	{ { IROp::Slt, IROp::OptAddConst }, 2, &ThreadedFused<IROp::Slt, IROp::OptAddConst> },
	{ { IROp::ShrImm, IROp::Or }, 2, &ThreadedFused<IROp::ShrImm, IROp::Or> },
	{ { IROp::NWDcExitIfEq, IROp::Mov }, 2, &ThreadedFused<IROp::NWDcExitIfEq, IROp::Mov> },
	{ { IROp::NWG_FMov_FMov_FMov_FMov, IROp::NWG_FMov_FMov_FMov_FMov }, 2, &ThreadedFused<IROp::NWG_FMov_FMov_FMov_FMov, IROp::NWG_FMov_FMov_FMov_FMov> },
	{ { IROp::ShrImm, IROp::ShlImm }, 2, &ThreadedFused<IROp::ShrImm, IROp::ShlImm> },
	{ { IROp::NWMovx2, IROp::NWMovx2 }, 2, &ThreadedFused<IROp::NWMovx2, IROp::NWMovx2> },
	{ { IROp::AndConst, IROp::AndConst }, 2, &ThreadedFused<IROp::AndConst, IROp::AndConst> },
	{ { IROp::SetConst, IROp::ExitToReg }, 2, &ThreadedFused<IROp::SetConst, IROp::ExitToReg> },
	{ { IROp::ShrImm, IROp::OptOrConst }, 2, &ThreadedFused<IROp::ShrImm, IROp::OptOrConst> },
	{ { IROp::Downcount, IROp::AddConst }, 2, &ThreadedFused<IROp::Downcount, IROp::AddConst> },
	{ { IROp::AndConst, IROp::SetConst }, 2, &ThreadedFused<IROp::AndConst, IROp::SetConst> },
	{ { IROp::OptAddConst, IROp::NWDcExitIfNeq }, 2, &ThreadedFused<IROp::OptAddConst, IROp::NWDcExitIfNeq> },
	{ { IROp::ExitToConstIfNeq, IROp::Mov }, 2, &ThreadedFused<IROp::ExitToConstIfNeq, IROp::Mov> },
	{ { IROp::Mov, IROp::AddConst }, 2, &ThreadedFused<IROp::Mov, IROp::AddConst> },
	{ { IROp::StoreFloat, IROp::LoadFloat }, 2, &ThreadedFused<IROp::StoreFloat, IROp::LoadFloat> },
	{ { IROp::Add, IROp::Add }, 2, &ThreadedFused<IROp::Add, IROp::Add> },
	{ { IROp::NWG_ExitIfNeq_Load32, IROp::ExitToConst }, 2, &ThreadedFused<IROp::NWG_ExitIfNeq_Load32, IROp::ExitToConst> },
	{ { IROp::NWDcLoad32, IROp::Mov }, 2, &ThreadedFused<IROp::NWDcLoad32, IROp::Mov> },
	{ { IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32AddConst }, 2, &ThreadedFused<IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32AddConst> },
	{ { IROp::Load32, IROp::AddConst }, 2, &ThreadedFused<IROp::Load32, IROp::AddConst> },
	{ { IROp::OptAddConst, IROp::Load32 }, 2, &ThreadedFused<IROp::OptAddConst, IROp::Load32> },
	{ { IROp::Downcount, IROp::ExitToConstIfLeZ }, 2, &ThreadedFused<IROp::Downcount, IROp::ExitToConstIfLeZ> },
	{ { IROp::SetConst, IROp::SltU }, 2, &ThreadedFused<IROp::SetConst, IROp::SltU> },
	{ { IROp::AddConst, IROp::Mov }, 2, &ThreadedFused<IROp::AddConst, IROp::Mov> },
	{ { IROp::ShlImm, IROp::ShlImm }, 2, &ThreadedFused<IROp::ShlImm, IROp::ShlImm> },
	{ { IROp::NWSetConstStore32, IROp::NWSetConstStore32 }, 2, &ThreadedFused<IROp::NWSetConstStore32, IROp::NWSetConstStore32> },
	{ { IROp::AndConst, IROp::NWDcSetConstx2 }, 2, &ThreadedFused<IROp::AndConst, IROp::NWDcSetConstx2> },
	{ { IROp::ExitToConstIfNeq, IROp::OptAddConst }, 2, &ThreadedFused<IROp::ExitToConstIfNeq, IROp::OptAddConst> },
	{ { IROp::Downcount, IROp::ShlImm }, 2, &ThreadedFused<IROp::Downcount, IROp::ShlImm> },
	{ { IROp::OptAddConst, IROp::NWG_ExitIfNeq_Load32 }, 2, &ThreadedFused<IROp::OptAddConst, IROp::NWG_ExitIfNeq_Load32> },
	{ { IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32 }, 2, &ThreadedFused<IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32> },
	{ { IROp::NWG_Dc_Load32_Load32, IROp::NWLoad32x2 }, 2, &ThreadedFused<IROp::NWG_Dc_Load32_Load32, IROp::NWLoad32x2> },
	{ { IROp::Or, IROp::ShlImm }, 2, &ThreadedFused<IROp::Or, IROp::ShlImm> },
	{ { IROp::Store32, IROp::ExitToConst }, 2, &ThreadedFused<IROp::Store32, IROp::ExitToConst> },
	{ { IROp::NWG_Store32_OptAddConst, IROp::NWG_OptAddConst_Store32 }, 2, &ThreadedFused<IROp::NWG_Store32_OptAddConst, IROp::NWG_OptAddConst_Store32> },
	{ { IROp::Store8, IROp::Store8 }, 2, &ThreadedFused<IROp::Store8, IROp::Store8> },
	{ { IROp::Store32, IROp::AndConst }, 2, &ThreadedFused<IROp::Store32, IROp::AndConst> },
	{ { IROp::NWLoad32x3, IROp::OptAddConst }, 2, &ThreadedFused<IROp::NWLoad32x3, IROp::OptAddConst> },
	{ { IROp::Downcount, IROp::Load16 }, 2, &ThreadedFused<IROp::Downcount, IROp::Load16> },
	{ { IROp::Downcount, IROp::Load8 }, 2, &ThreadedFused<IROp::Downcount, IROp::Load8> },
	{ { IROp::NWStore32x3, IROp::Store32 }, 2, &ThreadedFused<IROp::NWStore32x3, IROp::Store32> },
	{ { IROp::OptAddConst, IROp::AndConst }, 2, &ThreadedFused<IROp::OptAddConst, IROp::AndConst> },
	{ { IROp::OptAddConst, IROp::Slt }, 2, &ThreadedFused<IROp::OptAddConst, IROp::Slt> },
	{ { IROp::Store32, IROp::Load16Ext }, 2, &ThreadedFused<IROp::Store32, IROp::Load16Ext> },
	{ { IROp::Load32, IROp::Mov }, 2, &ThreadedFused<IROp::Load32, IROp::Mov> },
	{ { IROp::ShrImm, IROp::ShrImm }, 2, &ThreadedFused<IROp::ShrImm, IROp::ShrImm> },
	{ { IROp::Load16Ext, IROp::Store32 }, 2, &ThreadedFused<IROp::Load16Ext, IROp::Store32> },
	{ { IROp::Store16, IROp::OptAddConst }, 2, &ThreadedFused<IROp::Store16, IROp::OptAddConst> },
	{ { IROp::AndConst, IROp::NWDcExitIfEq }, 2, &ThreadedFused<IROp::AndConst, IROp::NWDcExitIfEq> },
	{ { IROp::AndConst, IROp::OrConst }, 2, &ThreadedFused<IROp::AndConst, IROp::OrConst> },
	{ { IROp::Load32, IROp::Store32 }, 2, &ThreadedFused<IROp::Load32, IROp::Store32> },
	{ { IROp::FNeg, IROp::FNeg }, 2, &ThreadedFused<IROp::FNeg, IROp::FNeg> },
	{ { IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32x2 }, 2, &ThreadedFused<IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32x2> },
	{ { IROp::Downcount, IROp::SltConst }, 2, &ThreadedFused<IROp::Downcount, IROp::SltConst> },
	{ { IROp::ExitToConstIfEq, IROp::Load8 }, 2, &ThreadedFused<IROp::ExitToConstIfEq, IROp::Load8> },
	{ { IROp::Or, IROp::Or }, 2, &ThreadedFused<IROp::Or, IROp::Or> },
	{ { IROp::OptOrConst, IROp::NWStore32Load32 }, 2, &ThreadedFused<IROp::OptOrConst, IROp::NWStore32Load32> },
	{ { IROp::NWLoad32AddConst, IROp::NWJrRa }, 2, &ThreadedFused<IROp::NWLoad32AddConst, IROp::NWJrRa> },
	{ { IROp::Add, IROp::Load8 }, 2, &ThreadedFused<IROp::Add, IROp::Load8> },
	{ { IROp::ExitToConstIfEq, IROp::NWDcSetConstx2 }, 2, &ThreadedFused<IROp::ExitToConstIfEq, IROp::NWDcSetConstx2> },
	{ { IROp::NWSetConstExitIfEq, IROp::Load32 }, 2, &ThreadedFused<IROp::NWSetConstExitIfEq, IROp::Load32> },
	{ { IROp::Load8, IROp::ExitToConst }, 2, &ThreadedFused<IROp::Load8, IROp::ExitToConst> },
	{ { IROp::ShlImm, IROp::OptAddConst }, 2, &ThreadedFused<IROp::ShlImm, IROp::OptAddConst> },
	{ { IROp::NWDcExitIfEq, IROp::Load32 }, 2, &ThreadedFused<IROp::NWDcExitIfEq, IROp::Load32> },
	{ { IROp::Load8, IROp::Load8 }, 2, &ThreadedFused<IROp::Load8, IROp::Load8> },
	{ { IROp::NWSetConstx2, IROp::NWSetConstExit }, 2, &ThreadedFused<IROp::NWSetConstx2, IROp::NWSetConstExit> },
	{ { IROp::Load32, IROp::AndConst }, 2, &ThreadedFused<IROp::Load32, IROp::AndConst> },
	{ { IROp::NWG_Dc_SetConst_ExitIfEq, IROp::Load32 }, 2, &ThreadedFused<IROp::NWG_Dc_SetConst_ExitIfEq, IROp::Load32> },
	{ { IROp::NWDcLoad32, IROp::OptAddConst }, 2, &ThreadedFused<IROp::NWDcLoad32, IROp::OptAddConst> },
	{ { IROp::AddConst, IROp::NWDcExitIfEq }, 2, &ThreadedFused<IROp::AddConst, IROp::NWDcExitIfEq> },
	{ { IROp::SltConst, IROp::OptAddConst }, 2, &ThreadedFused<IROp::SltConst, IROp::OptAddConst> },
	{ { IROp::Load32, IROp::NWDcExitIfNeq }, 2, &ThreadedFused<IROp::Load32, IROp::NWDcExitIfNeq> },
	{ { IROp::NWStore32Load32, IROp::ShrImm }, 2, &ThreadedFused<IROp::NWStore32Load32, IROp::ShrImm> },
	{ { IROp::Load32, IROp::ShlImm }, 2, &ThreadedFused<IROp::Load32, IROp::ShlImm> },
	{ { IROp::FAdd, IROp::FAdd }, 2, &ThreadedFused<IROp::FAdd, IROp::FAdd> },
	{ { IROp::Slt, IROp::Store32 }, 2, &ThreadedFused<IROp::Slt, IROp::Store32> },
	{ { IROp::Mov, IROp::ShrImm }, 2, &ThreadedFused<IROp::Mov, IROp::ShrImm> },
	{ { IROp::Mov, IROp::NWDcExitIfEq }, 2, &ThreadedFused<IROp::Mov, IROp::NWDcExitIfEq> },
	{ { IROp::NWStore32x3, IROp::NWStore32x3 }, 2, &ThreadedFused<IROp::NWStore32x3, IROp::NWStore32x3> },
	{ { IROp::ShlImm, IROp::NWMovx2 }, 2, &ThreadedFused<IROp::ShlImm, IROp::NWMovx2> },
	{ { IROp::And, IROp::Add }, 2, &ThreadedFused<IROp::And, IROp::Add> },
	{ { IROp::Downcount, IROp::ShrImm }, 2, &ThreadedFused<IROp::Downcount, IROp::ShrImm> },
	{ { IROp::NWG_Dc_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32 }, 2, &ThreadedFused<IROp::NWG_Dc_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32> },
	{ { IROp::NWStore32x2, IROp::Load32 }, 2, &ThreadedFused<IROp::NWStore32x2, IROp::Load32> },
	{ { IROp::ShlImm, IROp::OrConst }, 2, &ThreadedFused<IROp::ShlImm, IROp::OrConst> },
	{ { IROp::Store32, IROp::NWDcExitIfEq }, 2, &ThreadedFused<IROp::Store32, IROp::NWDcExitIfEq> },
	{ { IROp::NWMovx2, IROp::Mov }, 2, &ThreadedFused<IROp::NWMovx2, IROp::Mov> },
	{ { IROp::NWG_ExitIfNeq_Load32, IROp::Load32 }, 2, &ThreadedFused<IROp::NWG_ExitIfNeq_Load32, IROp::Load32> },
	{ { IROp::AddConst, IROp::NWStore32x3 }, 2, &ThreadedFused<IROp::AddConst, IROp::NWStore32x3> },
	{ { IROp::AndConst, IROp::ShrImm }, 2, &ThreadedFused<IROp::AndConst, IROp::ShrImm> },
	{ { IROp::Mov, IROp::Load32 }, 2, &ThreadedFused<IROp::Mov, IROp::Load32> },
	{ { IROp::ExitToConstIfEq, IROp::Store32 }, 2, &ThreadedFused<IROp::ExitToConstIfEq, IROp::Store32> },
	{ { IROp::NWG_ExitIfEq_Load32, IROp::ExitToConst }, 2, &ThreadedFused<IROp::NWG_ExitIfEq_Load32, IROp::ExitToConst> },
	{ { IROp::NWDcExitIfEq, IROp::NWG_Load32_Exit }, 2, &ThreadedFused<IROp::NWDcExitIfEq, IROp::NWG_Load32_Exit> },
	{ { IROp::NWDcExitIfNeq, IROp::Mov }, 2, &ThreadedFused<IROp::NWDcExitIfNeq, IROp::Mov> },
	{ { IROp::NWSetConstx2, IROp::NWSetConstExitIfEq }, 2, &ThreadedFused<IROp::NWSetConstx2, IROp::NWSetConstExitIfEq> },
	{ { IROp::NWDcLoad32, IROp::And }, 2, &ThreadedFused<IROp::NWDcLoad32, IROp::And> },
	{ { IROp::NWStore32x2, IROp::ExitToConstIfNeq }, 2, &ThreadedFused<IROp::NWStore32x2, IROp::ExitToConstIfNeq> },
	{ { IROp::NWStore32Load32, IROp::NWStore32Load32 }, 2, &ThreadedFused<IROp::NWStore32Load32, IROp::NWStore32Load32> },
	{ { IROp::FMovFromGPR, IROp::FCvtSW }, 2, &ThreadedFused<IROp::FMovFromGPR, IROp::FCvtSW> },
	{ { IROp::FSub, IROp::FSub }, 2, &ThreadedFused<IROp::FSub, IROp::FSub> },
	{ { IROp::NWDcLoad32, IROp::NWG_OptAddConst_AndConst_ExitToReg }, 2, &ThreadedFused<IROp::NWDcLoad32, IROp::NWG_OptAddConst_AndConst_ExitToReg> },
	{ { IROp::Load32, IROp::Add }, 2, &ThreadedFused<IROp::Load32, IROp::Add> },
	{ { IROp::AndConst, IROp::ShlImm }, 2, &ThreadedFused<IROp::AndConst, IROp::ShlImm> },
	{ { IROp::NWLoad32x2, IROp::NWG_Store32_OptAddConst }, 2, &ThreadedFused<IROp::NWLoad32x2, IROp::NWG_Store32_OptAddConst> },
	{ { IROp::NWDcMov, IROp::Mov }, 2, &ThreadedFused<IROp::NWDcMov, IROp::Mov> },
	{ { IROp::Sub, IROp::Sub }, 2, &ThreadedFused<IROp::Sub, IROp::Sub> },
	{ { IROp::NWDcExitIfEq, IROp::AndConst }, 2, &ThreadedFused<IROp::NWDcExitIfEq, IROp::AndConst> },
	{ { IROp::NWG_Dc_OptAddConst_Store32, IROp::NWG_Mov_Store32 }, 2, &ThreadedFused<IROp::NWG_Dc_OptAddConst_Store32, IROp::NWG_Mov_Store32> },
	{ { IROp::NWG_Load32_Load32_Load32_Load32, IROp::OptAddConst }, 2, &ThreadedFused<IROp::NWG_Load32_Load32_Load32_Load32, IROp::OptAddConst> },
	{ { IROp::NWLoad32AddConst, IROp::NWAndConstExitToReg }, 2, &ThreadedFused<IROp::NWLoad32AddConst, IROp::NWAndConstExitToReg> },
	{ { IROp::ExitToConstIfNeq, IROp::Sub }, 2, &ThreadedFused<IROp::ExitToConstIfNeq, IROp::Sub> },
	{ { IROp::NWDcExitIfNeq, IROp::Load32 }, 2, &ThreadedFused<IROp::NWDcExitIfNeq, IROp::Load32> },
	{ { IROp::ExitToConstIfNeq, IROp::Load8 }, 2, &ThreadedFused<IROp::ExitToConstIfNeq, IROp::Load8> },
	{ { IROp::Mov, IROp::OptAddConst }, 2, &ThreadedFused<IROp::Mov, IROp::OptAddConst> },
	{ { IROp::NWLoad32x2, IROp::OptAddConst }, 2, &ThreadedFused<IROp::NWLoad32x2, IROp::OptAddConst> },
	{ { IROp::OptAddConst, IROp::NWStoreFloatx2 }, 2, &ThreadedFused<IROp::OptAddConst, IROp::NWStoreFloatx2> },
	{ { IROp::SltU, IROp::NWDcExitIfEq }, 2, &ThreadedFused<IROp::SltU, IROp::NWDcExitIfEq> },
	{ { IROp::AndConst, IROp::NWSetConstx2 }, 2, &ThreadedFused<IROp::AndConst, IROp::NWSetConstx2> },
	{ { IROp::StoreFloat, IROp::OptAddConst }, 2, &ThreadedFused<IROp::StoreFloat, IROp::OptAddConst> },
	{ { IROp::AddConst, IROp::OptAndConst }, 2, &ThreadedFused<IROp::AddConst, IROp::OptAndConst> },
	{ { IROp::Downcount, IROp::NWAndConstExitToReg }, 2, &ThreadedFused<IROp::Downcount, IROp::NWAndConstExitToReg> },
	{ { IROp::Or, IROp::OptAddConst }, 2, &ThreadedFused<IROp::Or, IROp::OptAddConst> },
	{ { IROp::NWDcSetConstx2, IROp::NWSetConstx2 }, 2, &ThreadedFused<IROp::NWDcSetConstx2, IROp::NWSetConstx2> },
	{ { IROp::NWDcMov, IROp::NWSetConstExit }, 2, &ThreadedFused<IROp::NWDcMov, IROp::NWSetConstExit> },
	{ { IROp::NWStoreFloatx2, IROp::StoreFloat }, 2, &ThreadedFused<IROp::NWStoreFloatx2, IROp::StoreFloat> },
	{ { IROp::Load16Ext, IROp::OptAddConst }, 2, &ThreadedFused<IROp::Load16Ext, IROp::OptAddConst> },
	{ { IROp::ShlImm, IROp::Sub }, 2, &ThreadedFused<IROp::ShlImm, IROp::Sub> },
	{ { IROp::NWDcLoadFloat, IROp::LoadFloat }, 2, &ThreadedFused<IROp::NWDcLoadFloat, IROp::LoadFloat> },
	{ { IROp::Load32, IROp::OptAndConst }, 2, &ThreadedFused<IROp::Load32, IROp::OptAndConst> },
	{ { IROp::Downcount, IROp::Store32 }, 2, &ThreadedFused<IROp::Downcount, IROp::Store32> },
	{ { IROp::Downcount, IROp::ExitToConstIfLtZ }, 2, &ThreadedFused<IROp::Downcount, IROp::ExitToConstIfLtZ> },
	{ { IROp::Mov, IROp::Add }, 2, &ThreadedFused<IROp::Mov, IROp::Add> },
	{ { IROp::SltU, IROp::NWDcExit }, 2, &ThreadedFused<IROp::SltU, IROp::NWDcExit> },
	{ { IROp::OrConst, IROp::ShlImm }, 2, &ThreadedFused<IROp::OrConst, IROp::ShlImm> },
	{ { IROp::SltConst, IROp::ExitToConstIfEq }, 2, &ThreadedFused<IROp::SltConst, IROp::ExitToConstIfEq> },
	{ { IROp::OptOrConst, IROp::Store32 }, 2, &ThreadedFused<IROp::OptOrConst, IROp::Store32> },
	{ { IROp::NWG_LoadFloat_LoadFloat_LoadFloat, IROp::NWG_LoadFloat_LoadFloat_LoadFloat }, 2, &ThreadedFused<IROp::NWG_LoadFloat_LoadFloat_LoadFloat, IROp::NWG_LoadFloat_LoadFloat_LoadFloat> },
	{ { IROp::ShlImm, IROp::ShrImm }, 2, &ThreadedFused<IROp::ShlImm, IROp::ShrImm> },
	{ { IROp::NWG_Store32_Mov, IROp::NWG_Store32_Mov }, 2, &ThreadedFused<IROp::NWG_Store32_Mov, IROp::NWG_Store32_Mov> },
	{ { IROp::Load32, IROp::NWG_ShlImm_Add_Load32 }, 2, &ThreadedFused<IROp::Load32, IROp::NWG_ShlImm_Add_Load32> },
	{ { IROp::NWMovx2, IROp::NWDcExitIfEq }, 2, &ThreadedFused<IROp::NWMovx2, IROp::NWDcExitIfEq> },
	{ { IROp::SltU, IROp::Sub }, 2, &ThreadedFused<IROp::SltU, IROp::Sub> },
	{ { IROp::OptAndConst, IROp::Or }, 2, &ThreadedFused<IROp::OptAndConst, IROp::Or> },
	{ { IROp::Store32, IROp::NWAndConstExitToReg }, 2, &ThreadedFused<IROp::Store32, IROp::NWAndConstExitToReg> },
	{ { IROp::NWG_Add_Store32, IROp::Slt }, 2, &ThreadedFused<IROp::NWG_Add_Store32, IROp::Slt> },
	{ { IROp::OrConst, IROp::NWSetConstx2 }, 2, &ThreadedFused<IROp::OrConst, IROp::NWSetConstx2> },
	{ { IROp::Downcount, IROp::Load16Ext }, 2, &ThreadedFused<IROp::Downcount, IROp::Load16Ext> },
	{ { IROp::ShlImm, IROp::AndConst }, 2, &ThreadedFused<IROp::ShlImm, IROp::AndConst> },
	{ { IROp::SetConst, IROp::Slt }, 2, &ThreadedFused<IROp::SetConst, IROp::Slt> },
	{ { IROp::AndConst, IROp::AddConst }, 2, &ThreadedFused<IROp::AndConst, IROp::AddConst> },
	{ { IROp::NWDcExitIfEq, IROp::AddConst }, 2, &ThreadedFused<IROp::NWDcExitIfEq, IROp::AddConst> },
	{ { IROp::Add, IROp::OptAddConst }, 2, &ThreadedFused<IROp::Add, IROp::OptAddConst> },
	{ { IROp::NWDcLoadFloat, IROp::FCmp }, 2, &ThreadedFused<IROp::NWDcLoadFloat, IROp::FCmp> },
	{ { IROp::NWDcSetConstx2, IROp::NWSetConstExit }, 2, &ThreadedFused<IROp::NWDcSetConstx2, IROp::NWSetConstExit> },
	{ { IROp::SltConst, IROp::Downcount }, 2, &ThreadedFused<IROp::SltConst, IROp::Downcount> },
	{ { IROp::And, IROp::AddConst }, 2, &ThreadedFused<IROp::And, IROp::AddConst> },
	{ { IROp::ExitToConstIfEq, IROp::OptAddConst }, 2, &ThreadedFused<IROp::ExitToConstIfEq, IROp::OptAddConst> },
	{ { IROp::Sub, IROp::Add }, 2, &ThreadedFused<IROp::Sub, IROp::Add> },
	{ { IROp::AndConst, IROp::NWDcExitIfNeq }, 2, &ThreadedFused<IROp::AndConst, IROp::NWDcExitIfNeq> },
	{ { IROp::Store32, IROp::NWSetConstExit }, 2, &ThreadedFused<IROp::Store32, IROp::NWSetConstExit> },
	{ { IROp::AddConst, IROp::NWSetConstx2 }, 2, &ThreadedFused<IROp::AddConst, IROp::NWSetConstx2> },
	{ { IROp::OptAddConst, IROp::ExitToConstIfGtZ }, 2, &ThreadedFused<IROp::OptAddConst, IROp::ExitToConstIfGtZ> },
	{ { IROp::Store8, IROp::OptAddConst }, 2, &ThreadedFused<IROp::Store8, IROp::OptAddConst> },
	{ { IROp::AndConst, IROp::Load32 }, 2, &ThreadedFused<IROp::AndConst, IROp::Load32> },
	{ { IROp::NWDcExitIfEq, IROp::NWMovx2 }, 2, &ThreadedFused<IROp::NWDcExitIfEq, IROp::NWMovx2> },
	{ { IROp::SltU, IROp::NWMovx2 }, 2, &ThreadedFused<IROp::SltU, IROp::NWMovx2> },
	{ { IROp::ShlImm, IROp::ExitToConstIfNeq }, 2, &ThreadedFused<IROp::ShlImm, IROp::ExitToConstIfNeq> },
	{ { IROp::NWDcExitIfEq, IROp::OptAddConst }, 2, &ThreadedFused<IROp::NWDcExitIfEq, IROp::OptAddConst> },
	{ { IROp::Downcount, IROp::FMov }, 2, &ThreadedFused<IROp::Downcount, IROp::FMov> },
	{ { IROp::OptAndConst, IROp::OptAndConst }, 2, &ThreadedFused<IROp::OptAndConst, IROp::OptAndConst> },
	{ { IROp::Downcount, IROp::Add }, 2, &ThreadedFused<IROp::Downcount, IROp::Add> },
	{ { IROp::NWDcLoad32, IROp::AddConst }, 2, &ThreadedFused<IROp::NWDcLoad32, IROp::AddConst> },
	{ { IROp::OptAndConst, IROp::ExitToConstIfNeq }, 2, &ThreadedFused<IROp::OptAndConst, IROp::ExitToConstIfNeq> },
	{ { IROp::AddConst, IROp::LoadVec4 }, 2, &ThreadedFused<IROp::AddConst, IROp::LoadVec4> },
	{ { IROp::AndConst, IROp::NWG_Dc_SetConst_ExitIfEq }, 2, &ThreadedFused<IROp::AndConst, IROp::NWG_Dc_SetConst_ExitIfEq> },
	{ { IROp::NWDcOptAddConst, IROp::ShlImm }, 2, &ThreadedFused<IROp::NWDcOptAddConst, IROp::ShlImm> },
	{ { IROp::ExitToConstIfLeZ, IROp::NWDcExitIfNeq }, 2, &ThreadedFused<IROp::ExitToConstIfLeZ, IROp::NWDcExitIfNeq> },
	{ { IROp::NWStore32x2, IROp::Mov }, 2, &ThreadedFused<IROp::NWStore32x2, IROp::Mov> },
	{ { IROp::Sub, IROp::SltU }, 2, &ThreadedFused<IROp::Sub, IROp::SltU> },
	{ { IROp::NWSetConstx2, IROp::ExitToConstIfNeq }, 2, &ThreadedFused<IROp::NWSetConstx2, IROp::ExitToConstIfNeq> },
	{ { IROp::NWDcMov, IROp::NWMovx2 }, 2, &ThreadedFused<IROp::NWDcMov, IROp::NWMovx2> },
	{ { IROp::NWG_ShlImm_Add, IROp::Load16Ext }, 2, &ThreadedFused<IROp::NWG_ShlImm_Add, IROp::Load16Ext> },
	{ { IROp::Add, IROp::ShrImm }, 2, &ThreadedFused<IROp::Add, IROp::ShrImm> },
	{ { IROp::Store32, IROp::NWJrRa }, 2, &ThreadedFused<IROp::Store32, IROp::NWJrRa> },
	{ { IROp::ExitToConstIfNeq, IROp::AndConst }, 2, &ThreadedFused<IROp::ExitToConstIfNeq, IROp::AndConst> },
	{ { IROp::NWDcLoad32, IROp::ExitToConst }, 2, &ThreadedFused<IROp::NWDcLoad32, IROp::ExitToConst> },
	{ { IROp::ExitToConstIfNeq, IROp::NWDcExitIfEq }, 2, &ThreadedFused<IROp::ExitToConstIfNeq, IROp::NWDcExitIfEq> },
	{ { IROp::NWLoad32x2, IROp::NWG_OptAddConst_AndConst_ExitToReg }, 2, &ThreadedFused<IROp::NWLoad32x2, IROp::NWG_OptAddConst_AndConst_ExitToReg> },
	{ { IROp::NWG_Dc_OptAddConst_Store32, IROp::Load32 }, 2, &ThreadedFused<IROp::NWG_Dc_OptAddConst_Store32, IROp::Load32> },
	{ { IROp::Store16, IROp::Load32 }, 2, &ThreadedFused<IROp::Store16, IROp::Load32> },
	{ { IROp::LoadFloat, IROp::FCmp }, 2, &ThreadedFused<IROp::LoadFloat, IROp::FCmp> },
	{ { IROp::Or, IROp::Mov }, 2, &ThreadedFused<IROp::Or, IROp::Mov> },
	{ { IROp::AndConst, IROp::Or }, 2, &ThreadedFused<IROp::AndConst, IROp::Or> },
	{ { IROp::NWG_Dc_Load32_Load32, IROp::Mov }, 2, &ThreadedFused<IROp::NWG_Dc_Load32_Load32, IROp::Mov> },
	{ { IROp::Load16, IROp::OptAndConst }, 2, &ThreadedFused<IROp::Load16, IROp::OptAndConst> },
	{ { IROp::ShlImm, IROp::AddConst }, 2, &ThreadedFused<IROp::ShlImm, IROp::AddConst> },
	{ { IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32x3 }, 2, &ThreadedFused<IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32x3> },
	{ { IROp::Load16Ext, IROp::NWG_ShlImm_Add }, 2, &ThreadedFused<IROp::Load16Ext, IROp::NWG_ShlImm_Add> },
	{ { IROp::NWDcOptAddConst, IROp::SltConst }, 2, &ThreadedFused<IROp::NWDcOptAddConst, IROp::SltConst> },
	{ { IROp::NWDcExitIfNeq, IROp::AndConst }, 2, &ThreadedFused<IROp::NWDcExitIfNeq, IROp::AndConst> },
	{ { IROp::NWG_SetConst_SetConst_ExitIfEq, IROp::Mov }, 2, &ThreadedFused<IROp::NWG_SetConst_SetConst_ExitIfEq, IROp::Mov> },
	{ { IROp::NWG_Mov_Store32, IROp::NWStore32x3 }, 2, &ThreadedFused<IROp::NWG_Mov_Store32, IROp::NWStore32x3> },
	{ { IROp::Mov, IROp::AndConst }, 2, &ThreadedFused<IROp::Mov, IROp::AndConst> },
	{ { IROp::NWStore32x3, IROp::NWDcExitIfNeq }, 2, &ThreadedFused<IROp::NWStore32x3, IROp::NWDcExitIfNeq> },
	{ { IROp::MfLo, IROp::Add }, 2, &ThreadedFused<IROp::MfLo, IROp::Add> },
	{ { IROp::AndConst, IROp::Store32 }, 2, &ThreadedFused<IROp::AndConst, IROp::Store32> },
	{ { IROp::NWDcExitIfEq, IROp::ShlImm }, 2, &ThreadedFused<IROp::NWDcExitIfEq, IROp::ShlImm> },
	{ { IROp::Downcount, IROp::Load8Ext }, 2, &ThreadedFused<IROp::Downcount, IROp::Load8Ext> },
	{ { IROp::And, IROp::Or }, 2, &ThreadedFused<IROp::And, IROp::Or> },
	{ { IROp::Load32, IROp::NWDcExitIfEq }, 2, &ThreadedFused<IROp::Load32, IROp::NWDcExitIfEq> },
	{ { IROp::NWDcExitIfNeq, IROp::ShrImm }, 2, &ThreadedFused<IROp::NWDcExitIfNeq, IROp::ShrImm> },
	{ { IROp::NWDcLoad32, IROp::NWG_ExitIfEq_Load32 }, 2, &ThreadedFused<IROp::NWDcLoad32, IROp::NWG_ExitIfEq_Load32> },
	{ { IROp::NWDcLoad32, IROp::Load8 }, 2, &ThreadedFused<IROp::NWDcLoad32, IROp::Load8> },
	{ { IROp::ShlImm, IROp::Load32 }, 2, &ThreadedFused<IROp::ShlImm, IROp::Load32> },
	{ { IROp::Load16Ext, IROp::OptFCvtSWFromGPR }, 2, &ThreadedFused<IROp::Load16Ext, IROp::OptFCvtSWFromGPR> },
	{ { IROp::NWDcExitIfEq, IROp::SltU }, 2, &ThreadedFused<IROp::NWDcExitIfEq, IROp::SltU> },
	{ { IROp::NWSetConstExitIfEq, IROp::ShlImm }, 2, &ThreadedFused<IROp::NWSetConstExitIfEq, IROp::ShlImm> },
	{ { IROp::Load8, IROp::Store8 }, 2, &ThreadedFused<IROp::Load8, IROp::Store8> },
	{ { IROp::Or, IROp::Store32 }, 2, &ThreadedFused<IROp::Or, IROp::Store32> },
	{ { IROp::Or, IROp::OptAndConst }, 2, &ThreadedFused<IROp::Or, IROp::OptAndConst> },
	{ { IROp::NWStore32x3, IROp::NWStore32x2 }, 2, &ThreadedFused<IROp::NWStore32x3, IROp::NWStore32x2> },
	{ { IROp::Load16Ext, IROp::Load16Ext }, 2, &ThreadedFused<IROp::Load16Ext, IROp::Load16Ext> },
	{ { IROp::Mov, IROp::NWDcSetConstx2 }, 2, &ThreadedFused<IROp::Mov, IROp::NWDcSetConstx2> },
	{ { IROp::AndConst, IROp::Mov }, 2, &ThreadedFused<IROp::AndConst, IROp::Mov> },
	{ { IROp::NWMovx2, IROp::ShrImm }, 2, &ThreadedFused<IROp::NWMovx2, IROp::ShrImm> },
	{ { IROp::Or, IROp::SltU }, 2, &ThreadedFused<IROp::Or, IROp::SltU> },
	{ { IROp::Sub, IROp::Or }, 2, &ThreadedFused<IROp::Sub, IROp::Or> },
	{ { IROp::Downcount, IROp::NWStore32x3 }, 2, &ThreadedFused<IROp::Downcount, IROp::NWStore32x3> },
	{ { IROp::NWLoad32AddConst, IROp::NWG_Store32_OptAddConst }, 2, &ThreadedFused<IROp::NWLoad32AddConst, IROp::NWG_Store32_OptAddConst> },
	{ { IROp::Load32, IROp::Store16 }, 2, &ThreadedFused<IROp::Load32, IROp::Store16> },
	{ { IROp::OrConst, IROp::ShrImm }, 2, &ThreadedFused<IROp::OrConst, IROp::ShrImm> },
	{ { IROp::OrConst, IROp::AndConst }, 2, &ThreadedFused<IROp::OrConst, IROp::AndConst> },
	{ { IROp::Mov, IROp::SltConst }, 2, &ThreadedFused<IROp::Mov, IROp::SltConst> },
	{ { IROp::Not, IROp::And }, 2, &ThreadedFused<IROp::Not, IROp::And> },
	{ { IROp::NWG_Add_Load32, IROp::Load32 }, 2, &ThreadedFused<IROp::NWG_Add_Load32, IROp::Load32> },
	{ { IROp::OptAndConst, IROp::ShrImm }, 2, &ThreadedFused<IROp::OptAndConst, IROp::ShrImm> },
	{ { IROp::Sub, IROp::Mult }, 2, &ThreadedFused<IROp::Sub, IROp::Mult> },
	{ { IROp::Add, IROp::Mult }, 2, &ThreadedFused<IROp::Add, IROp::Mult> },
	{ { IROp::NWDcExitIfNeq, IROp::Load8 }, 2, &ThreadedFused<IROp::NWDcExitIfNeq, IROp::Load8> },
	{ { IROp::NWG_ExitIfNeq_Load32, IROp::NWLoad32x3 }, 2, &ThreadedFused<IROp::NWG_ExitIfNeq_Load32, IROp::NWLoad32x3> },
	{ { IROp::NWG_Load32_Load32_Load32_Load32, IROp::Load32 }, 2, &ThreadedFused<IROp::NWG_Load32_Load32_Load32_Load32, IROp::Load32> },
	{ { IROp::Add, IROp::SltConst }, 2, &ThreadedFused<IROp::Add, IROp::SltConst> },
	{ { IROp::SltConst, IROp::Store32 }, 2, &ThreadedFused<IROp::SltConst, IROp::Store32> },
	{ { IROp::NWG_ExitIfEq_Load32, IROp::NWG_Load32_Load32_Load32_Load32 }, 2, &ThreadedFused<IROp::NWG_ExitIfEq_Load32, IROp::NWG_Load32_Load32_Load32_Load32> },
	{ { IROp::NWStore32x2, IROp::NWDcExitIfEq }, 2, &ThreadedFused<IROp::NWStore32x2, IROp::NWDcExitIfEq> },
	{ { IROp::Mov, IROp::NWG_OptAddConst_AndConst_ExitToReg }, 2, &ThreadedFused<IROp::Mov, IROp::NWG_OptAddConst_AndConst_ExitToReg> },
	{ { IROp::XorConst, IROp::ExitToConstIfEq }, 2, &ThreadedFused<IROp::XorConst, IROp::ExitToConstIfEq> },
	{ { IROp::SltU, IROp::XorConst }, 2, &ThreadedFused<IROp::SltU, IROp::XorConst> },
	{ { IROp::NWDcLoad32, IROp::SltU }, 2, &ThreadedFused<IROp::NWDcLoad32, IROp::SltU> },
	{ { IROp::OptOrConst, IROp::NWG_Store32_OptAddConst }, 2, &ThreadedFused<IROp::OptOrConst, IROp::NWG_Store32_OptAddConst> },
	{ { IROp::FMovToGPR, IROp::FMovToGPR }, 2, &ThreadedFused<IROp::FMovToGPR, IROp::FMovToGPR> },
	{ { IROp::MfLo, IROp::SarImm }, 2, &ThreadedFused<IROp::MfLo, IROp::SarImm> },
	{ { IROp::SarImm, IROp::Store16 }, 2, &ThreadedFused<IROp::SarImm, IROp::Store16> },
	{ { IROp::Load32, IROp::NWSetConstx2 }, 2, &ThreadedFused<IROp::Load32, IROp::NWSetConstx2> },
	{ { IROp::NWSetConstx2, IROp::NWG_ExitIfNeq_Load32 }, 2, &ThreadedFused<IROp::NWSetConstx2, IROp::NWG_ExitIfNeq_Load32> },
	{ { IROp::Load8, IROp::NWG_ExitIfNeq_Load32 }, 2, &ThreadedFused<IROp::Load8, IROp::NWG_ExitIfNeq_Load32> },
	{ { IROp::Store32, IROp::OrConst }, 2, &ThreadedFused<IROp::Store32, IROp::OrConst> },
	{ { IROp::OptAddConst, IROp::Mult }, 2, &ThreadedFused<IROp::OptAddConst, IROp::Mult> },
	{ { IROp::OptAddConst, IROp::ShlImm }, 2, &ThreadedFused<IROp::OptAddConst, IROp::ShlImm> },
	{ { IROp::NWG_Dc_Load32_Load32, IROp::SltU }, 2, &ThreadedFused<IROp::NWG_Dc_Load32_Load32, IROp::SltU> },
	{ { IROp::SltU, IROp::NWG_ExitIfNeq_Mov_Exit }, 2, &ThreadedFused<IROp::SltU, IROp::NWG_ExitIfNeq_Mov_Exit> },
	{ { IROp::ShrImm, IROp::Mov }, 2, &ThreadedFused<IROp::ShrImm, IROp::Mov> },
	{ { IROp::Store32, IROp::ExitToConstIfEq }, 2, &ThreadedFused<IROp::Store32, IROp::ExitToConstIfEq> },
	{ { IROp::Mov, IROp::ExitToConstIfEq }, 2, &ThreadedFused<IROp::Mov, IROp::ExitToConstIfEq> },
	{ { IROp::NWMovx2, IROp::NWG_Dc_SetConst_Exit }, 2, &ThreadedFused<IROp::NWMovx2, IROp::NWG_Dc_SetConst_Exit> },
	{ { IROp::OptAddConst, IROp::NWG_Add_Store32 }, 2, &ThreadedFused<IROp::OptAddConst, IROp::NWG_Add_Store32> },
	{ { IROp::Store32, IROp::NWG_SetConst_SetConst_ExitIfEq }, 2, &ThreadedFused<IROp::Store32, IROp::NWG_SetConst_SetConst_ExitIfEq> },
	{ { IROp::Load8, IROp::And }, 2, &ThreadedFused<IROp::Load8, IROp::And> },
	{ { IROp::NWSetConstx2, IROp::ExitToReg }, 2, &ThreadedFused<IROp::NWSetConstx2, IROp::ExitToReg> },
	{ { IROp::SetConstF, IROp::FCmp }, 2, &ThreadedFused<IROp::SetConstF, IROp::FCmp> },
	{ { IROp::AddConst, IROp::NWSetConstExit }, 2, &ThreadedFused<IROp::AddConst, IROp::NWSetConstExit> },
	{ { IROp::Load16, IROp::OptAddConst }, 2, &ThreadedFused<IROp::Load16, IROp::OptAddConst> },
	{ { IROp::Mov, IROp::NWJrRa }, 2, &ThreadedFused<IROp::Mov, IROp::NWJrRa> },
	{ { IROp::NWDcSetConstx2, IROp::ExitToReg }, 2, &ThreadedFused<IROp::NWDcSetConstx2, IROp::ExitToReg> },
	{ { IROp::FTrunc, IROp::FMovToGPR }, 2, &ThreadedFused<IROp::FTrunc, IROp::FMovToGPR> },
	{ { IROp::NWDcSetConstx2, IROp::ExitToConstIfNeq }, 2, &ThreadedFused<IROp::NWDcSetConstx2, IROp::ExitToConstIfNeq> },
	{ { IROp::Mov, IROp::Downcount }, 2, &ThreadedFused<IROp::Mov, IROp::Downcount> },
	{ { IROp::Load8, IROp::AndConst }, 2, &ThreadedFused<IROp::Load8, IROp::AndConst> },
	{ { IROp::ExitToConstIfEq, IROp::ShlImm }, 2, &ThreadedFused<IROp::ExitToConstIfEq, IROp::ShlImm> },
	{ { IROp::NWDcOptAddConst, IROp::OptAddConst }, 2, &ThreadedFused<IROp::NWDcOptAddConst, IROp::OptAddConst> },
	{ { IROp::AddConst, IROp::SltU }, 2, &ThreadedFused<IROp::AddConst, IROp::SltU> },
	{ { IROp::Store32, IROp::NWSetConstStore32 }, 2, &ThreadedFused<IROp::Store32, IROp::NWSetConstStore32> },
	{ { IROp::NWG_ExitIfNeq_Load32, IROp::NWG_Load32_Load32_Load32_Load32 }, 2, &ThreadedFused<IROp::NWG_ExitIfNeq_Load32, IROp::NWG_Load32_Load32_Load32_Load32> },
	{ { IROp::SetConst, IROp::Load32Right }, 2, &ThreadedFused<IROp::SetConst, IROp::Load32Right> },
	{ { IROp::OptAddConst, IROp::OptAndConst }, 2, &ThreadedFused<IROp::OptAddConst, IROp::OptAndConst> },
	{ { IROp::Load8, IROp::OptFCvtSWFromGPR }, 2, &ThreadedFused<IROp::Load8, IROp::OptFCvtSWFromGPR> },
	{ { IROp::ExitToConstIfNeq, IROp::ShrImm }, 2, &ThreadedFused<IROp::ExitToConstIfNeq, IROp::ShrImm> },
	{ { IROp::Load16Ext, IROp::Load32 }, 2, &ThreadedFused<IROp::Load16Ext, IROp::Load32> },
	{ { IROp::NWG_ShlImm_Add, IROp::Add }, 2, &ThreadedFused<IROp::NWG_ShlImm_Add, IROp::Add> },
	{ { IROp::NWG_Store32_Mov, IROp::NWG_Mov_Store32 }, 2, &ThreadedFused<IROp::NWG_Store32_Mov, IROp::NWG_Mov_Store32> },
	{ { IROp::NWDcLoad32, IROp::NWSetConstExitIfEq }, 2, &ThreadedFused<IROp::NWDcLoad32, IROp::NWSetConstExitIfEq> },
	{ { IROp::SltU, IROp::OptAndConst }, 2, &ThreadedFused<IROp::SltU, IROp::OptAndConst> },
	{ { IROp::OptAddConst, IROp::Load16Ext }, 2, &ThreadedFused<IROp::OptAddConst, IROp::Load16Ext> },
	{ { IROp::Downcount, IROp::OptAndConst }, 2, &ThreadedFused<IROp::Downcount, IROp::OptAndConst> },
	{ { IROp::NWMovx2, IROp::NWSetConstExit }, 2, &ThreadedFused<IROp::NWMovx2, IROp::NWSetConstExit> },
	{ { IROp::OptAndConst, IROp::SltU }, 2, &ThreadedFused<IROp::OptAndConst, IROp::SltU> },
	{ { IROp::NWG_Add_Store32, IROp::Load32 }, 2, &ThreadedFused<IROp::NWG_Add_Store32, IROp::Load32> },
	{ { IROp::OrConst, IROp::AddConst }, 2, &ThreadedFused<IROp::OrConst, IROp::AddConst> },
	{ { IROp::FpCondToReg, IROp::SetConst }, 2, &ThreadedFused<IROp::FpCondToReg, IROp::SetConst> },
	{ { IROp::NWSetConstx2, IROp::NWSetConstx2 }, 2, &ThreadedFused<IROp::NWSetConstx2, IROp::NWSetConstx2> },
	{ { IROp::Downcount, IROp::FCmp }, 2, &ThreadedFused<IROp::Downcount, IROp::FCmp> },
	{ { IROp::Mov, IROp::ShlImm }, 2, &ThreadedFused<IROp::Mov, IROp::ShlImm> },
	{ { IROp::OptFCvtSWFromGPR, IROp::SetConstF }, 2, &ThreadedFused<IROp::OptFCvtSWFromGPR, IROp::SetConstF> },
	{ { IROp::NWStoreFloatx2, IROp::NWG_Dc_SetConst_Exit }, 2, &ThreadedFused<IROp::NWStoreFloatx2, IROp::NWG_Dc_SetConst_Exit> },
	{ { IROp::ShrImm, IROp::OptAddConst }, 2, &ThreadedFused<IROp::ShrImm, IROp::OptAddConst> },
	{ { IROp::Or, IROp::NWG_Dc_SetConst_ExitIfEq }, 2, &ThreadedFused<IROp::Or, IROp::NWG_Dc_SetConst_ExitIfEq> },
	{ { IROp::NWG_Store32_Mov, IROp::NWStore32x3 }, 2, &ThreadedFused<IROp::NWG_Store32_Mov, IROp::NWStore32x3> },
	{ { IROp::OptAndConst, IROp::OptOrConst }, 2, &ThreadedFused<IROp::OptAndConst, IROp::OptOrConst> },
	{ { IROp::ExitToConstIfNeq, IROp::Load16 }, 2, &ThreadedFused<IROp::ExitToConstIfNeq, IROp::Load16> },
	{ { IROp::NWG_Dc_Load32_Load32, IROp::NWLoad32AddConst }, 2, &ThreadedFused<IROp::NWG_Dc_Load32_Load32, IROp::NWLoad32AddConst> },
	{ { IROp::Load16, IROp::OptFCvtSWFromGPR }, 2, &ThreadedFused<IROp::Load16, IROp::OptFCvtSWFromGPR> },
	{ { IROp::NWG_Store32_OptAddConst, IROp::Store32 }, 2, &ThreadedFused<IROp::NWG_Store32_OptAddConst, IROp::Store32> },
	{ { IROp::Mov, IROp::NWG_ShlImm_Add }, 2, &ThreadedFused<IROp::Mov, IROp::NWG_ShlImm_Add> },
	{ { IROp::Mov, IROp::NWG_Dc_SetConst_SetConst_Exit }, 2, &ThreadedFused<IROp::Mov, IROp::NWG_Dc_SetConst_SetConst_Exit> },
	{ { IROp::Downcount, IROp::ExitToConstIfGtZ }, 2, &ThreadedFused<IROp::Downcount, IROp::ExitToConstIfGtZ> },
	{ { IROp::Load16, IROp::Mov }, 2, &ThreadedFused<IROp::Load16, IROp::Mov> },
	{ { IROp::LoadFloat, IROp::FAdd }, 2, &ThreadedFused<IROp::LoadFloat, IROp::FAdd> },
	{ { IROp::Load32, IROp::NWG_Dc_SetConst_Exit }, 2, &ThreadedFused<IROp::Load32, IROp::NWG_Dc_SetConst_Exit> },
	{ { IROp::NWSetConstx2, IROp::NWG_SetConst_SetConst_Exit }, 2, &ThreadedFused<IROp::NWSetConstx2, IROp::NWG_SetConst_SetConst_Exit> },
	{ { IROp::NWG_FMov_FMov, IROp::FMov }, 2, &ThreadedFused<IROp::NWG_FMov_FMov, IROp::FMov> },
	{ { IROp::NWDcOptAddConst, IROp::Slt }, 2, &ThreadedFused<IROp::NWDcOptAddConst, IROp::Slt> },
	{ { IROp::Add, IROp::AddConst }, 2, &ThreadedFused<IROp::Add, IROp::AddConst> },
	{ { IROp::NWG_FMov_FMov_FMov_FMov, IROp::StoreVec4 }, 2, &ThreadedFused<IROp::NWG_FMov_FMov_FMov_FMov, IROp::StoreVec4> },
	{ { IROp::SltUConst, IROp::Mov }, 2, &ThreadedFused<IROp::SltUConst, IROp::Mov> },
	{ { IROp::OptAddConst, IROp::ExitToConstIfEq }, 2, &ThreadedFused<IROp::OptAddConst, IROp::ExitToConstIfEq> },
	{ { IROp::NWDcOptAddConst, IROp::ExitToConstIfEq }, 2, &ThreadedFused<IROp::NWDcOptAddConst, IROp::ExitToConstIfEq> },
	{ { IROp::NWStore32x2, IROp::OptAddConst }, 2, &ThreadedFused<IROp::NWStore32x2, IROp::OptAddConst> },
	{ { IROp::ExitToConstIfLeZ, IROp::Load32 }, 2, &ThreadedFused<IROp::ExitToConstIfLeZ, IROp::Load32> },
	{ { IROp::NWG_ShlImm_Add, IROp::ShlImm }, 2, &ThreadedFused<IROp::NWG_ShlImm_Add, IROp::ShlImm> },
	{ { IROp::NWDcExitIfNeq, IROp::AddConst }, 2, &ThreadedFused<IROp::NWDcExitIfNeq, IROp::AddConst> },
	{ { IROp::NWSetConstStore32, IROp::Mov }, 2, &ThreadedFused<IROp::NWSetConstStore32, IROp::Mov> },
	{ { IROp::NWDcLoad32, IROp::NWG_ExitIfNeq_Load32 }, 2, &ThreadedFused<IROp::NWDcLoad32, IROp::NWG_ExitIfNeq_Load32> },
	{ { IROp::Load32, IROp::NWG_Add_Store32 }, 2, &ThreadedFused<IROp::Load32, IROp::NWG_Add_Store32> },
	{ { IROp::NWSetConstx2, IROp::NWSetConstExitIfNeq }, 2, &ThreadedFused<IROp::NWSetConstx2, IROp::NWSetConstExitIfNeq> },
	{ { IROp::NWDcExitIfNeq, IROp::OptAddConst }, 2, &ThreadedFused<IROp::NWDcExitIfNeq, IROp::OptAddConst> },
	{ { IROp::NWDcExitIfEq, IROp::NWLoad32AddConst }, 2, &ThreadedFused<IROp::NWDcExitIfEq, IROp::NWLoad32AddConst> },
	{ { IROp::Downcount, IROp::Sub }, 2, &ThreadedFused<IROp::Downcount, IROp::Sub> },
	{ { IROp::NWDcExitIfNeq, IROp::NWG_Mov_Exit }, 2, &ThreadedFused<IROp::NWDcExitIfNeq, IROp::NWG_Mov_Exit> },
	{ { IROp::Add, IROp::SltU }, 2, &ThreadedFused<IROp::Add, IROp::SltU> },
	{ { IROp::NWLoad32x3, IROp::NWStore32x3 }, 2, &ThreadedFused<IROp::NWLoad32x3, IROp::NWStore32x3> },
	{ { IROp::NWSetConstExitIfEq, IROp::Mov }, 2, &ThreadedFused<IROp::NWSetConstExitIfEq, IROp::Mov> },
	{ { IROp::AndConst, IROp::SltUConst }, 2, &ThreadedFused<IROp::AndConst, IROp::SltUConst> },
	{ { IROp::NWSetConstx2, IROp::NWG_SetConst_SetConst_ExitIfEq }, 2, &ThreadedFused<IROp::NWSetConstx2, IROp::NWG_SetConst_SetConst_ExitIfEq> },
	{ { IROp::Slt, IROp::NWG_Dc_SetConst_ExitIfEq }, 2, &ThreadedFused<IROp::Slt, IROp::NWG_Dc_SetConst_ExitIfEq> },
	{ { IROp::LoadFloat, IROp::OptAddConst }, 2, &ThreadedFused<IROp::LoadFloat, IROp::OptAddConst> },
	{ { IROp::Store32, IROp::LoadFloat }, 2, &ThreadedFused<IROp::Store32, IROp::LoadFloat> },
	{ { IROp::FRound, IROp::FRound }, 2, &ThreadedFused<IROp::FRound, IROp::FRound> },
	{ { IROp::Add, IROp::NWDcExit }, 2, &ThreadedFused<IROp::Add, IROp::NWDcExit> },
	{ { IROp::NWG_Dc_SetConst_ExitIfEq, IROp::ShrImm }, 2, &ThreadedFused<IROp::NWG_Dc_SetConst_ExitIfEq, IROp::ShrImm> },
	{ { IROp::SltU, IROp::ShlImm }, 2, &ThreadedFused<IROp::SltU, IROp::ShlImm> },
	{ { IROp::NWMovx2, IROp::ExitToConstIfEq }, 2, &ThreadedFused<IROp::NWMovx2, IROp::ExitToConstIfEq> },
	{ { IROp::Load8, IROp::OptAddConst }, 2, &ThreadedFused<IROp::Load8, IROp::OptAddConst> },
	{ { IROp::Load16Ext, IROp::FMovFromGPR }, 2, &ThreadedFused<IROp::Load16Ext, IROp::FMovFromGPR> },
	{ { IROp::OptAndConst, IROp::Mov }, 2, &ThreadedFused<IROp::OptAndConst, IROp::Mov> },
	{ { IROp::AddConst, IROp::AndConst }, 2, &ThreadedFused<IROp::AddConst, IROp::AndConst> },
	{ { IROp::Or, IROp::AddConst }, 2, &ThreadedFused<IROp::Or, IROp::AddConst> },
	{ { IROp::FAdd, IROp::StoreFloat }, 2, &ThreadedFused<IROp::FAdd, IROp::StoreFloat> },
	{ { IROp::FpCondToReg, IROp::LoadFloat }, 2, &ThreadedFused<IROp::FpCondToReg, IROp::LoadFloat> },
	{ { IROp::FpCondToReg, IROp::ExitToConstIfEq }, 2, &ThreadedFused<IROp::FpCondToReg, IROp::ExitToConstIfEq> },
	{ { IROp::LoadVec4, IROp::StoreVec4 }, 2, &ThreadedFused<IROp::LoadVec4, IROp::StoreVec4> },
	{ { IROp::LoadFloat, IROp::NWG_Load32_Load32_Load32_Load32 }, 2, &ThreadedFused<IROp::LoadFloat, IROp::NWG_Load32_Load32_Load32_Load32> },
	{ { IROp::NWG_OptAddConst_Store32, IROp::OptAddConst }, 2, &ThreadedFused<IROp::NWG_OptAddConst_Store32, IROp::OptAddConst> },
	{ { IROp::Downcount, IROp::NWStoreFloatx2 }, 2, &ThreadedFused<IROp::Downcount, IROp::NWStoreFloatx2> },
	{ { IROp::Load8, IROp::AddConst }, 2, &ThreadedFused<IROp::Load8, IROp::AddConst> },
	{ { IROp::NWSetConstStore32, IROp::Store32 }, 2, &ThreadedFused<IROp::NWSetConstStore32, IROp::Store32> },
	{ { IROp::OptAndConst, IROp::AndConst }, 2, &ThreadedFused<IROp::OptAndConst, IROp::AndConst> },
	{ { IROp::Not, IROp::OptAndConst }, 2, &ThreadedFused<IROp::Not, IROp::OptAndConst> },
	{ { IROp::ShrImm, IROp::Add }, 2, &ThreadedFused<IROp::ShrImm, IROp::Add> },
	{ { IROp::SetConstF, IROp::SetConstF }, 2, &ThreadedFused<IROp::SetConstF, IROp::SetConstF> },
	{ { IROp::OptAndConst, IROp::ShlImm }, 2, &ThreadedFused<IROp::OptAndConst, IROp::ShlImm> },
	{ { IROp::AddConst, IROp::Add }, 2, &ThreadedFused<IROp::AddConst, IROp::Add> },
	{ { IROp::StoreFloat, IROp::NWAndConstExitToReg }, 2, &ThreadedFused<IROp::StoreFloat, IROp::NWAndConstExitToReg> },
	{ { IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Store32_OptAddConst }, 2, &ThreadedFused<IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Store32_OptAddConst> },
	{ { IROp::Add, IROp::Mov }, 2, &ThreadedFused<IROp::Add, IROp::Mov> },
	{ { IROp::OptAddConst, IROp::NWSetConstExit }, 2, &ThreadedFused<IROp::OptAddConst, IROp::NWSetConstExit> },
	{ { IROp::Vec2Unpack16To32, IROp::Vec2Unpack16To32 }, 2, &ThreadedFused<IROp::Vec2Unpack16To32, IROp::Vec2Unpack16To32> },
	{ { IROp::NWDcLoadFloat, IROp::NWG_LoadFloat_LoadFloat_LoadFloat }, 2, &ThreadedFused<IROp::NWDcLoadFloat, IROp::NWG_LoadFloat_LoadFloat_LoadFloat> },
	{ { IROp::NWDcExitIfEq, IROp::NWG_Load32_Load32_Load32_Load32 }, 2, &ThreadedFused<IROp::NWDcExitIfEq, IROp::NWG_Load32_Load32_Load32_Load32> },
	{ { IROp::FCvtSW, IROp::LoadFloat }, 2, &ThreadedFused<IROp::FCvtSW, IROp::LoadFloat> },
	{ { IROp::MfLo, IROp::NWG_ShlImm_Add_LoadFloat }, 2, &ThreadedFused<IROp::MfLo, IROp::NWG_ShlImm_Add_LoadFloat> },
	{ { IROp::Load32, IROp::Or }, 2, &ThreadedFused<IROp::Load32, IROp::Or> },
	{ { IROp::Load32, IROp::And }, 2, &ThreadedFused<IROp::Load32, IROp::And> },
	{ { IROp::AddConst, IROp::NWG_Store32_Mov }, 2, &ThreadedFused<IROp::AddConst, IROp::NWG_Store32_Mov> },
	{ { IROp::NWLoad32AddConst, IROp::Store32 }, 2, &ThreadedFused<IROp::NWLoad32AddConst, IROp::Store32> },
	{ { IROp::Add, IROp::AndConst }, 2, &ThreadedFused<IROp::Add, IROp::AndConst> },
	{ { IROp::SltU, IROp::Add }, 2, &ThreadedFused<IROp::SltU, IROp::Add> },
	{ { IROp::FNeg, IROp::Vec4Slt }, 2, &ThreadedFused<IROp::FNeg, IROp::Vec4Slt> },
	{ { IROp::OptAddConst, IROp::StoreFloat }, 2, &ThreadedFused<IROp::OptAddConst, IROp::StoreFloat> },
	{ { IROp::Vec4Init, IROp::Vec4Blend }, 2, &ThreadedFused<IROp::Vec4Init, IROp::Vec4Blend> },
	{ { IROp::Downcount, IROp::ExitToPC }, 2, &ThreadedFused<IROp::Downcount, IROp::ExitToPC> },
	{ { IROp::ShlImm, IROp::SetConst }, 2, &ThreadedFused<IROp::ShlImm, IROp::SetConst> },
	{ { IROp::FNeg, IROp::NWG_FMov_FMov }, 2, &ThreadedFused<IROp::FNeg, IROp::NWG_FMov_FMov> },
	{ { IROp::SetConstF, IROp::FAdd }, 2, &ThreadedFused<IROp::SetConstF, IROp::FAdd> },
	{ { IROp::NWLoadFloatx2, IROp::OptAddConst }, 2, &ThreadedFused<IROp::NWLoadFloatx2, IROp::OptAddConst> },
	{ { IROp::NWStore32x2, IROp::NWDcExitIfNeq }, 2, &ThreadedFused<IROp::NWStore32x2, IROp::NWDcExitIfNeq> },
	{ { IROp::Add, IROp::Store16 }, 2, &ThreadedFused<IROp::Add, IROp::Store16> },
	{ { IROp::OptAddConst, IROp::SltConst }, 2, &ThreadedFused<IROp::OptAddConst, IROp::SltConst> },
	{ { IROp::NWLoad32AddConst, IROp::AndConst }, 2, &ThreadedFused<IROp::NWLoad32AddConst, IROp::AndConst> },
	{ { IROp::LoadFloat, IROp::ExitToConst }, 2, &ThreadedFused<IROp::LoadFloat, IROp::ExitToConst> },
	{ { IROp::ExitToConstIfNeq, IROp::Or }, 2, &ThreadedFused<IROp::ExitToConstIfNeq, IROp::Or> },
	{ { IROp::NWStore32x3, IROp::NWSetConstStore32 }, 2, &ThreadedFused<IROp::NWStore32x3, IROp::NWSetConstStore32> },
	{ { IROp::ShlImm, IROp::NWDcExitIfNeq }, 2, &ThreadedFused<IROp::ShlImm, IROp::NWDcExitIfNeq> },
	{ { IROp::OrConst, IROp::NWStore32x3 }, 2, &ThreadedFused<IROp::OrConst, IROp::NWStore32x3> },
	{ { IROp::NWSetConstStore32, IROp::NWDcExitIfNeq }, 2, &ThreadedFused<IROp::NWSetConstStore32, IROp::NWDcExitIfNeq> },
	{ { IROp::Add, IROp::NWMovx2 }, 2, &ThreadedFused<IROp::Add, IROp::NWMovx2> },
	{ { IROp::StoreFloat, IROp::FMov }, 2, &ThreadedFused<IROp::StoreFloat, IROp::FMov> },
	{ { IROp::NWG_Store32_OptAddConst, IROp::OptAddConst }, 2, &ThreadedFused<IROp::NWG_Store32_OptAddConst, IROp::OptAddConst> },
	{ { IROp::Downcount, IROp::Vec4VfpuMultiDot }, 2, &ThreadedFused<IROp::Downcount, IROp::Vec4VfpuMultiDot> },
	{ { IROp::NWG_LoadFloat_LoadFloat_LoadFloat, IROp::OptAddConst }, 2, &ThreadedFused<IROp::NWG_LoadFloat_LoadFloat_LoadFloat, IROp::OptAddConst> },
	{ { IROp::SetConst, IROp::Store8 }, 2, &ThreadedFused<IROp::SetConst, IROp::Store8> },
	{ { IROp::LoadVec4, IROp::NWG_FMov_FMov_FMov_FMov }, 2, &ThreadedFused<IROp::LoadVec4, IROp::NWG_FMov_FMov_FMov_FMov> },
	{ { IROp::Slt, IROp::NWG_ExitIfEq_Load32 }, 2, &ThreadedFused<IROp::Slt, IROp::NWG_ExitIfEq_Load32> },
	{ { IROp::NWSetConstStore32, IROp::AndConst }, 2, &ThreadedFused<IROp::NWSetConstStore32, IROp::AndConst> },
	{ { IROp::LoadFloat, IROp::OptExitToConstIfEqElse }, 2, &ThreadedFused<IROp::LoadFloat, IROp::OptExitToConstIfEqElse> },
	{ { IROp::OptAndConst, IROp::Store32 }, 2, &ThreadedFused<IROp::OptAndConst, IROp::Store32> },
	{ { IROp::AndConst, IROp::SetConst, IROp::ExitToReg }, 3, &ThreadedFused<IROp::AndConst, IROp::SetConst, IROp::ExitToReg> },
	{ { IROp::ExitToConstIfNeq, IROp::OptAddConst, IROp::ExitToConst }, 3, &ThreadedFused<IROp::ExitToConstIfNeq, IROp::OptAddConst, IROp::ExitToConst> },
	{ { IROp::LoadVec4, IROp::LoadVec4, IROp::LoadVec4, IROp::LoadVec4 }, 4, &ThreadedFused<IROp::LoadVec4, IROp::LoadVec4, IROp::LoadVec4, IROp::LoadVec4> },
	{ { IROp::AddConst, IROp::Mov, IROp::NWSetConstExit }, 3, &ThreadedFused<IROp::AddConst, IROp::Mov, IROp::NWSetConstExit> },
	{ { IROp::NWG_Store32_OptAddConst, IROp::NWG_OptAddConst_Store32, IROp::NWStore32x2, IROp::ExitToConstIfNeq }, 4, &ThreadedFused<IROp::NWG_Store32_OptAddConst, IROp::NWG_OptAddConst_Store32, IROp::NWStore32x2, IROp::ExitToConstIfNeq> },
	{ { IROp::FMul, IROp::FAdd }, 2, &ThreadedFused<IROp::FMul, IROp::FAdd> },
	{ { IROp::AndConst, IROp::NWDcSetConst, IROp::ExitToReg }, 3, &ThreadedFused<IROp::AndConst, IROp::NWDcSetConst, IROp::ExitToReg> },
	{ { IROp::NWStore32x3, IROp::Store32, IROp::NWAndConstExitToReg }, 3, &ThreadedFused<IROp::NWStore32x3, IROp::Store32, IROp::NWAndConstExitToReg> },
	{ { IROp::ShrImm, IROp::Or, IROp::ShlImm, IROp::NWMovx2 }, 4, &ThreadedFused<IROp::ShrImm, IROp::Or, IROp::ShlImm, IROp::NWMovx2> },
	{ { IROp::ShlImm, IROp::ExitToConstIfNeq, IROp::Sub, IROp::SltU }, 4, &ThreadedFused<IROp::ShlImm, IROp::ExitToConstIfNeq, IROp::Sub, IROp::SltU> },
	{ { IROp::ShrImm, IROp::ShrImm, IROp::ShlImm, IROp::Or }, 4, &ThreadedFused<IROp::ShrImm, IROp::ShrImm, IROp::ShlImm, IROp::Or> },
	{ { IROp::AndConst, IROp::ShrImm, IROp::AndConst }, 3, &ThreadedFused<IROp::AndConst, IROp::ShrImm, IROp::AndConst> },
	{ { IROp::Store32, IROp::Load16Ext, IROp::Store32, IROp::Load16Ext }, 4, &ThreadedFused<IROp::Store32, IROp::Load16Ext, IROp::Store32, IROp::Load16Ext> },
	{ { IROp::NWDcLoad32, IROp::SltU, IROp::XorConst, IROp::ExitToConstIfEq }, 4, &ThreadedFused<IROp::NWDcLoad32, IROp::SltU, IROp::XorConst, IROp::ExitToConstIfEq> },
	{ { IROp::LoadFloat, IROp::FMul }, 2, &ThreadedFused<IROp::LoadFloat, IROp::FMul> },
	{ { IROp::NWG_Dc_Load32_Load32, IROp::SltU, IROp::NWG_ExitIfNeq_Mov_Exit }, 3, &ThreadedFused<IROp::NWG_Dc_Load32_Load32, IROp::SltU, IROp::NWG_ExitIfNeq_Mov_Exit> },
	{ { IROp::FCmp, IROp::FpCondToReg, IROp::ExitToConstIfEq }, 3, &ThreadedFused<IROp::FCmp, IROp::FpCondToReg, IROp::ExitToConstIfEq> },
	{ { IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32AddConst, IROp::NWJrRa }, 4, &ThreadedFused<IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32AddConst, IROp::NWJrRa> },
	{ { IROp::NWG_Store32_Mov, IROp::NWG_Store32_Mov, IROp::NWStore32x3 }, 3, &ThreadedFused<IROp::NWG_Store32_Mov, IROp::NWG_Store32_Mov, IROp::NWStore32x3> },
	{ { IROp::OptAndConst, IROp::ExitToConstIfEq }, 2, &ThreadedFused<IROp::OptAndConst, IROp::ExitToConstIfEq> },
	{ { IROp::Slt, IROp::NWG_ExitIfEq_Load32, IROp::ExitToConst }, 3, &ThreadedFused<IROp::Slt, IROp::NWG_ExitIfEq_Load32, IROp::ExitToConst> },
	{ { IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32AddConst, IROp::NWAndConstExitToReg }, 3, &ThreadedFused<IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32AddConst, IROp::NWAndConstExitToReg> },
	{ { IROp::NWLoad32x3, IROp::NWG_OptAddConst_AndConst_ExitToReg }, 2, &ThreadedFused<IROp::NWLoad32x3, IROp::NWG_OptAddConst_AndConst_ExitToReg> },
	{ { IROp::ShrImm, IROp::Mult }, 2, &ThreadedFused<IROp::ShrImm, IROp::Mult> },
	{ { IROp::ShlImm, IROp::ExitToConst }, 2, &ThreadedFused<IROp::ShlImm, IROp::ExitToConst> },
	{ { IROp::OptAddConst, IROp::NWG_Add_Store32, IROp::Slt, IROp::Store32 }, 4, &ThreadedFused<IROp::OptAddConst, IROp::NWG_Add_Store32, IROp::Slt, IROp::Store32> },
	{ { IROp::NWG_ExitIfNeq_Load32, IROp::NWLoad32x3, IROp::OptAddConst, IROp::NWJrRa }, 4, &ThreadedFused<IROp::NWG_ExitIfNeq_Load32, IROp::NWLoad32x3, IROp::OptAddConst, IROp::NWJrRa> },
	{ { IROp::SltConst, IROp::OptAddConst, IROp::ExitToConstIfNeq }, 3, &ThreadedFused<IROp::SltConst, IROp::OptAddConst, IROp::ExitToConstIfNeq> },
	{ { IROp::AndConst, IROp::NWSetConstx2, IROp::ExitToReg }, 3, &ThreadedFused<IROp::AndConst, IROp::NWSetConstx2, IROp::ExitToReg> },
	{ { IROp::NWG_ExitIfNeq_Load32, IROp::Load32, IROp::NWDcExitIfNeq, IROp::NWG_Load32_Exit }, 4, &ThreadedFused<IROp::NWG_ExitIfNeq_Load32, IROp::Load32, IROp::NWDcExitIfNeq, IROp::NWG_Load32_Exit> },
	{ { IROp::NWG_Dc_OptAddConst_Store32, IROp::Load32, IROp::NWSetConstx2 }, 3, &ThreadedFused<IROp::NWG_Dc_OptAddConst_Store32, IROp::Load32, IROp::NWSetConstx2> },
	{ { IROp::NWDcLoad32, IROp::Load16 }, 2, &ThreadedFused<IROp::NWDcLoad32, IROp::Load16> },
	{ { IROp::ShlImm, IROp::Mov }, 2, &ThreadedFused<IROp::ShlImm, IROp::Mov> },
	{ { IROp::AndConst, IROp::ExitToConstIfEq }, 2, &ThreadedFused<IROp::AndConst, IROp::ExitToConstIfEq> },
	{ { IROp::StoreVec4, IROp::StoreVec4, IROp::StoreVec4, IROp::StoreVec4 }, 4, &ThreadedFused<IROp::StoreVec4, IROp::StoreVec4, IROp::StoreVec4, IROp::StoreVec4> },
	{ { IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32x2, IROp::OptAddConst, IROp::NWJrRa }, 4, &ThreadedFused<IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32x2, IROp::OptAddConst, IROp::NWJrRa> },
	{ { IROp::NWDcMov, IROp::NWMovx2, IROp::Mov, IROp::NWSetConstExit }, 4, &ThreadedFused<IROp::NWDcMov, IROp::NWMovx2, IROp::Mov, IROp::NWSetConstExit> },
	{ { IROp::NWDcLoad32, IROp::Mov, IROp::NWG_OptAddConst_AndConst_ExitToReg }, 3, &ThreadedFused<IROp::NWDcLoad32, IROp::Mov, IROp::NWG_OptAddConst_AndConst_ExitToReg> },
	{ { IROp::MfLo, IROp::SltU, IROp::SarImm, IROp::ExitToConstIfEq }, 4, &ThreadedFused<IROp::MfLo, IROp::SltU, IROp::SarImm, IROp::ExitToConstIfEq> },
	{ { IROp::ExitToConstIfNeq, IROp::NWDcExitIfNeq }, 2, &ThreadedFused<IROp::ExitToConstIfNeq, IROp::NWDcExitIfNeq> },
	{ { IROp::NWLoad32x2, IROp::NWG_Store32_OptAddConst, IROp::NWG_OptAddConst_Store32, IROp::NWStore32x2 }, 4, &ThreadedFused<IROp::NWLoad32x2, IROp::NWG_Store32_OptAddConst, IROp::NWG_OptAddConst_Store32, IROp::NWStore32x2> },
	{ { IROp::ShrImm, IROp::AndConst, IROp::Or, IROp::ShrImm }, 4, &ThreadedFused<IROp::ShrImm, IROp::AndConst, IROp::Or, IROp::ShrImm> },
	{ { IROp::Add, IROp::SltU, IROp::Load16 }, 3, &ThreadedFused<IROp::Add, IROp::SltU, IROp::Load16> },
	{ { IROp::OrConst, IROp::OrConst, IROp::NWSetConstx2, IROp::NWSetConstExitIfEq }, 4, &ThreadedFused<IROp::OrConst, IROp::OrConst, IROp::NWSetConstx2, IROp::NWSetConstExitIfEq> },
	{ { IROp::Load32, IROp::AddConst, IROp::NWStore32x2, IROp::NWDcExitIfEq }, 4, &ThreadedFused<IROp::Load32, IROp::AddConst, IROp::NWStore32x2, IROp::NWDcExitIfEq> },
	{ { IROp::AndConst, IROp::NWDcSetConstx2, IROp::ExitToReg }, 3, &ThreadedFused<IROp::AndConst, IROp::NWDcSetConstx2, IROp::ExitToReg> },
	{ { IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot }, 4, &ThreadedFused<IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot> },
	{ { IROp::Store32, IROp::AddConst, IROp::NWStore32x2, IROp::Load32 }, 4, &ThreadedFused<IROp::Store32, IROp::AddConst, IROp::NWStore32x2, IROp::Load32> },
	{ { IROp::Store32, IROp::AddConst, IROp::Store32, IROp::NWSetConstExit }, 4, &ThreadedFused<IROp::Store32, IROp::AddConst, IROp::Store32, IROp::NWSetConstExit> },
	{ { IROp::OrConst, IROp::ShrImm, IROp::AndConst, IROp::ShlImm }, 4, &ThreadedFused<IROp::OrConst, IROp::ShrImm, IROp::AndConst, IROp::ShlImm> },
	{ { IROp::AndConst, IROp::OrConst, IROp::OrConst, IROp::ShlImm }, 4, &ThreadedFused<IROp::AndConst, IROp::OrConst, IROp::OrConst, IROp::ShlImm> },
	{ { IROp::Or, IROp::OptAddConst, IROp::AndConst, IROp::Store32 }, 4, &ThreadedFused<IROp::Or, IROp::OptAddConst, IROp::AndConst, IROp::Store32> },
	{ { IROp::OrConst, IROp::AndConst, IROp::Load32, IROp::ShlImm }, 4, &ThreadedFused<IROp::OrConst, IROp::AndConst, IROp::Load32, IROp::ShlImm> },
	{ { IROp::Sub, IROp::NWG_ShlImm_Add }, 2, &ThreadedFused<IROp::Sub, IROp::NWG_ShlImm_Add> },
	{ { IROp::Add, IROp::SltConst, IROp::Store32, IROp::NWG_SetConst_SetConst_ExitIfEq }, 4, &ThreadedFused<IROp::Add, IROp::SltConst, IROp::Store32, IROp::NWG_SetConst_SetConst_ExitIfEq> },
	{ { IROp::ShlImm, IROp::ShlImm, IROp::Or }, 3, &ThreadedFused<IROp::ShlImm, IROp::ShlImm, IROp::Or> },
	{ { IROp::FCmp, IROp::FpCondToReg, IROp::LoadFloat, IROp::OptExitToConstIfEqElse }, 4, &ThreadedFused<IROp::FCmp, IROp::FpCondToReg, IROp::LoadFloat, IROp::OptExitToConstIfEqElse> },
	{ { IROp::NWMovx2, IROp::Store32 }, 2, &ThreadedFused<IROp::NWMovx2, IROp::Store32> },
	{ { IROp::StoreFloat, IROp::NWSetConstExit }, 2, &ThreadedFused<IROp::StoreFloat, IROp::NWSetConstExit> },
	{ { IROp::OptAndConst, IROp::NWSetConstExitIfEq }, 2, &ThreadedFused<IROp::OptAndConst, IROp::NWSetConstExitIfEq> },
	{ { IROp::FMul, IROp::FMul }, 2, &ThreadedFused<IROp::FMul, IROp::FMul> },
	{ { IROp::NWSetConstStore32, IROp::AndConst, IROp::NWDcSetConst, IROp::ExitToReg }, 4, &ThreadedFused<IROp::NWSetConstStore32, IROp::AndConst, IROp::NWDcSetConst, IROp::ExitToReg> },
	{ { IROp::FMovFromGPR, IROp::FCvtSW, IROp::FCmp, IROp::FpCondToReg }, 4, &ThreadedFused<IROp::FMovFromGPR, IROp::FCvtSW, IROp::FCmp, IROp::FpCondToReg> },
	{ { IROp::Load32, IROp::AndConst, IROp::NWDcSetConst, IROp::ExitToReg }, 4, &ThreadedFused<IROp::Load32, IROp::AndConst, IROp::NWDcSetConst, IROp::ExitToReg> },
	{ { IROp::AndConst, IROp::SetPC }, 2, &ThreadedFused<IROp::AndConst, IROp::SetPC> },
	{ { IROp::SetConstF, IROp::FCmp, IROp::FpCondToReg }, 3, &ThreadedFused<IROp::SetConstF, IROp::FCmp, IROp::FpCondToReg> },
	{ { IROp::FpCondToReg, IROp::ExitToConstIfNeq }, 2, &ThreadedFused<IROp::FpCondToReg, IROp::ExitToConstIfNeq> },
	{ { IROp::NWG_Store32_Mov, IROp::NWSetConstExit }, 2, &ThreadedFused<IROp::NWG_Store32_Mov, IROp::NWSetConstExit> },
	{ { IROp::ShrImm, IROp::NWSetConstExitIfEq, IROp::ShlImm, IROp::Or }, 4, &ThreadedFused<IROp::ShrImm, IROp::NWSetConstExitIfEq, IROp::ShlImm, IROp::Or> },
	{ { IROp::FCmp, IROp::FpCondToReg, IROp::SetConst, IROp::OptExitToConstIfNeqElse }, 4, &ThreadedFused<IROp::FCmp, IROp::FpCondToReg, IROp::SetConst, IROp::OptExitToConstIfNeqElse> },
	{ { IROp::NWDcMov, IROp::NWG_ExitIfEq_Mov }, 2, &ThreadedFused<IROp::NWDcMov, IROp::NWG_ExitIfEq_Mov> },
	{ { IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32AddConst, IROp::NWJrRa }, 3, &ThreadedFused<IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32AddConst, IROp::NWJrRa> },
	{ { IROp::Add, IROp::Load8, IROp::NWG_ExitIfNeq_Load32, IROp::ExitToConst }, 4, &ThreadedFused<IROp::Add, IROp::Load8, IROp::NWG_ExitIfNeq_Load32, IROp::ExitToConst> },
	{ { IROp::OptAndConst, IROp::Store32, IROp::OptAndConst, IROp::ExitToConstIfNeq }, 4, &ThreadedFused<IROp::OptAndConst, IROp::Store32, IROp::OptAndConst, IROp::ExitToConstIfNeq> },
	{ { IROp::Mov, IROp::ShrImm, IROp::Mov, IROp::ShrImm }, 4, &ThreadedFused<IROp::Mov, IROp::ShrImm, IROp::Mov, IROp::ShrImm> },
	{ { IROp::OptAddConst, IROp::ShlImm, IROp::OrConst, IROp::NWStore32x3 }, 4, &ThreadedFused<IROp::OptAddConst, IROp::ShlImm, IROp::OrConst, IROp::NWStore32x3> },
	{ { IROp::ShlImm, IROp::NWG_AddConst_Load32 }, 2, &ThreadedFused<IROp::ShlImm, IROp::NWG_AddConst_Load32> },
	{ { IROp::NWDcOptAddConst, IROp::SltConst, IROp::OptAddConst }, 3, &ThreadedFused<IROp::NWDcOptAddConst, IROp::SltConst, IROp::OptAddConst> },
	{ { IROp::And, IROp::AddConst, IROp::NWSetConstx2, IROp::NWSetConstExit }, 4, &ThreadedFused<IROp::And, IROp::AddConst, IROp::NWSetConstx2, IROp::NWSetConstExit> },
	{ { IROp::Store8, IROp::Store8, IROp::Store8, IROp::Store8 }, 4, &ThreadedFused<IROp::Store8, IROp::Store8, IROp::Store8, IROp::Store8> },
	{ { IROp::OptAndConst, IROp::Store16 }, 2, &ThreadedFused<IROp::OptAndConst, IROp::Store16> },
	{ { IROp::StoreVec4, IROp::NWAndConstExitToReg }, 2, &ThreadedFused<IROp::StoreVec4, IROp::NWAndConstExitToReg> },
	{ { IROp::StoreFloat, IROp::LoadFloat, IROp::StoreFloat, IROp::LoadFloat }, 4, &ThreadedFused<IROp::StoreFloat, IROp::LoadFloat, IROp::StoreFloat, IROp::LoadFloat> },
	{ { IROp::SetConstF, IROp::FMul }, 2, &ThreadedFused<IROp::SetConstF, IROp::FMul> },
	{ { IROp::AddConst, IROp::ExitToConstIfEq }, 2, &ThreadedFused<IROp::AddConst, IROp::ExitToConstIfEq> },
	{ { IROp::Vec4Sge, IROp::FNeg, IROp::FNeg, IROp::FNeg }, 4, &ThreadedFused<IROp::Vec4Sge, IROp::FNeg, IROp::FNeg, IROp::FNeg> },
	{ { IROp::FNeg, IROp::Vec4Slt, IROp::Vec4Pack31To8, IROp::Vec4Pack31To8 }, 4, &ThreadedFused<IROp::FNeg, IROp::Vec4Slt, IROp::Vec4Pack31To8, IROp::Vec4Pack31To8> },
	{ { IROp::NWStoreFloatx2, IROp::NWAndConstExitToReg }, 2, &ThreadedFused<IROp::NWStoreFloatx2, IROp::NWAndConstExitToReg> },
	{ { IROp::OptAddConst, IROp::Add }, 2, &ThreadedFused<IROp::OptAddConst, IROp::Add> },
	{ { IROp::OptAddConst, IROp::Or, IROp::Mov, IROp::NWSetConstExitIfNeq }, 4, &ThreadedFused<IROp::OptAddConst, IROp::Or, IROp::Mov, IROp::NWSetConstExitIfNeq> },
	{ { IROp::OptAddConst, IROp::AndConst, IROp::SetConst, IROp::ExitToReg }, 4, &ThreadedFused<IROp::OptAddConst, IROp::AndConst, IROp::SetConst, IROp::ExitToReg> },
	{ { IROp::ExitToConstIfNeq, IROp::SltConst }, 2, &ThreadedFused<IROp::ExitToConstIfNeq, IROp::SltConst> },
	{ { IROp::Sub, IROp::Sub, IROp::Or, IROp::Or }, 4, &ThreadedFused<IROp::Sub, IROp::Sub, IROp::Or, IROp::Or> },
	{ { IROp::ExitToConstIfEq, IROp::NWDcExitIfEq }, 2, &ThreadedFused<IROp::ExitToConstIfEq, IROp::NWDcExitIfEq> },
	{ { IROp::NWDcOptAddConst, IROp::SltUConst }, 2, &ThreadedFused<IROp::NWDcOptAddConst, IROp::SltUConst> },
	{ { IROp::NWDcSetConstx2, IROp::ExitToConstIfEq, IROp::NWDcSetConstx2, IROp::ExitToConstIfEq }, 4, &ThreadedFused<IROp::NWDcSetConstx2, IROp::ExitToConstIfEq, IROp::NWDcSetConstx2, IROp::ExitToConstIfEq> },
	{ { IROp::SltU, IROp::NWDcExitIfEq, IROp::NWMovx2, IROp::NWMovx2 }, 4, &ThreadedFused<IROp::SltU, IROp::NWDcExitIfEq, IROp::NWMovx2, IROp::NWMovx2> },
	{ { IROp::NWMovx2, IROp::NWDcExitIfEq, IROp::SltU, IROp::NWDcExit }, 4, &ThreadedFused<IROp::NWMovx2, IROp::NWDcExitIfEq, IROp::SltU, IROp::NWDcExit> },
	{ { IROp::ExitToConstIfEq, IROp::Load16 }, 2, &ThreadedFused<IROp::ExitToConstIfEq, IROp::Load16> },
	{ { IROp::ShlImm, IROp::ShlImm, IROp::Sub, IROp::Add }, 4, &ThreadedFused<IROp::ShlImm, IROp::ShlImm, IROp::Sub, IROp::Add> },
	{ { IROp::OptAddConst, IROp::Slt, IROp::OptAddConst, IROp::ExitToConstIfNeq }, 4, &ThreadedFused<IROp::OptAddConst, IROp::Slt, IROp::OptAddConst, IROp::ExitToConstIfNeq> },
	{ { IROp::NWG_OptAddConst_Store32, IROp::NWG_OptAddConst_Store32, IROp::NWStore32x2, IROp::OptAddConst }, 4, &ThreadedFused<IROp::NWG_OptAddConst_Store32, IROp::NWG_OptAddConst_Store32, IROp::NWStore32x2, IROp::OptAddConst> },
	{ { IROp::NWDcLoadFloat, IROp::FCmp, IROp::FpCondToReg }, 3, &ThreadedFused<IROp::NWDcLoadFloat, IROp::FCmp, IROp::FpCondToReg> },
	{ { IROp::OptAndConst, IROp::Or, IROp::ShrImm, IROp::Or }, 4, &ThreadedFused<IROp::OptAndConst, IROp::Or, IROp::ShrImm, IROp::Or> },
	{ { IROp::FMovToGPR, IROp::LoadVec4, IROp::FMovToGPR, IROp::FMovToGPR }, 4, &ThreadedFused<IROp::FMovToGPR, IROp::LoadVec4, IROp::FMovToGPR, IROp::FMovToGPR> },
	{ { IROp::FRecip, IROp::ShrImm, IROp::ShrImm, IROp::OptAndConst }, 4, &ThreadedFused<IROp::FRecip, IROp::ShrImm, IROp::ShrImm, IROp::OptAndConst> },
	{ { IROp::SetConst, IROp::OptExitToConstIfEqElse }, 2, &ThreadedFused<IROp::SetConst, IROp::OptExitToConstIfEqElse> },
	{ { IROp::NWG_Dc_Load32_Load32, IROp::Load32 }, 2, &ThreadedFused<IROp::NWG_Dc_Load32_Load32, IROp::Load32> },
	{ { IROp::StoreFloat, IROp::SetConstF, IROp::StoreFloat, IROp::NWG_Store32_Mov }, 4, &ThreadedFused<IROp::StoreFloat, IROp::SetConstF, IROp::StoreFloat, IROp::NWG_Store32_Mov> },
	{ { IROp::AndConst, IROp::NWG_LoadFloat_LoadFloat_LoadFloat, IROp::OptAddConst, IROp::NWStoreFloatx2 }, 4, &ThreadedFused<IROp::AndConst, IROp::NWG_LoadFloat_LoadFloat_LoadFloat, IROp::OptAddConst, IROp::NWStoreFloatx2> },
	{ { IROp::AndConst, IROp::AddConst, IROp::NWSetConstx2, IROp::ExitToConstIfNeq }, 4, &ThreadedFused<IROp::AndConst, IROp::AddConst, IROp::NWSetConstx2, IROp::ExitToConstIfNeq> },
	{ { IROp::NWSetConstx2, IROp::ExitToConstIfNeq, IROp::OptAddConst, IROp::OptAndConst }, 4, &ThreadedFused<IROp::NWSetConstx2, IROp::ExitToConstIfNeq, IROp::OptAddConst, IROp::OptAndConst> },
	{ { IROp::OptAndConst, IROp::And, IROp::Or, IROp::Store8 }, 4, &ThreadedFused<IROp::OptAndConst, IROp::And, IROp::Or, IROp::Store8> },
	{ { IROp::FMul, IROp::FMul, IROp::FMul, IROp::FMul }, 4, &ThreadedFused<IROp::FMul, IROp::FMul, IROp::FMul, IROp::FMul> },
	{ { IROp::NWG_LoadFloat_LoadFloat_LoadFloat, IROp::LoadFloat }, 2, &ThreadedFused<IROp::NWG_LoadFloat_LoadFloat_LoadFloat, IROp::LoadFloat> },
	{ { IROp::Sub, IROp::SarImm, IROp::Mov, IROp::Add }, 4, &ThreadedFused<IROp::Sub, IROp::SarImm, IROp::Mov, IROp::Add> },
	{ { IROp::AddConst, IROp::ExitToConst }, 2, &ThreadedFused<IROp::AddConst, IROp::ExitToConst> },
	{ { IROp::OptOrConst, IROp::NWG_OptAddConst_Store32 }, 2, &ThreadedFused<IROp::OptOrConst, IROp::NWG_OptAddConst_Store32> },
	{ { IROp::Load32, IROp::ExitToConstIfEq }, 2, &ThreadedFused<IROp::Load32, IROp::ExitToConstIfEq> },
	{ { IROp::NWDcExitIfEq, IROp::NWLoad32x3 }, 2, &ThreadedFused<IROp::NWDcExitIfEq, IROp::NWLoad32x3> },
	{ { IROp::Load16Ext, IROp::NWG_ShlImm_Add, IROp::Load16Ext }, 3, &ThreadedFused<IROp::Load16Ext, IROp::NWG_ShlImm_Add, IROp::Load16Ext> },
	{ { IROp::OptOrConst, IROp::NWStore32Load32, IROp::ShrImm, IROp::OptOrConst }, 4, &ThreadedFused<IROp::OptOrConst, IROp::NWStore32Load32, IROp::ShrImm, IROp::OptOrConst> },
	{ { IROp::NWMovx2, IROp::ExitToConstIfEq, IROp::SltU, IROp::NWDcExit }, 4, &ThreadedFused<IROp::NWMovx2, IROp::ExitToConstIfEq, IROp::SltU, IROp::NWDcExit> },
	{ { IROp::Load32, IROp::NWSetConstExitIfNeq }, 2, &ThreadedFused<IROp::Load32, IROp::NWSetConstExitIfNeq> },
	{ { IROp::SltConst, IROp::NWSetConstx2, IROp::NWSetConstExitIfEq, IROp::Load32 }, 4, &ThreadedFused<IROp::SltConst, IROp::NWSetConstx2, IROp::NWSetConstExitIfEq, IROp::Load32> },
	{ { IROp::Load32, IROp::NWG_ShlImm_Add_Load32, IROp::NWG_OptAddConst_Store32, IROp::NWJrRa }, 4, &ThreadedFused<IROp::Load32, IROp::NWG_ShlImm_Add_Load32, IROp::NWG_OptAddConst_Store32, IROp::NWJrRa> },
	{ { IROp::NWDcLoad32, IROp::Mov, IROp::NWG_ShlImm_Add, IROp::Mov }, 4, &ThreadedFused<IROp::NWDcLoad32, IROp::Mov, IROp::NWG_ShlImm_Add, IROp::Mov> },
	{ { IROp::NWG_Add_Store32, IROp::Load32, IROp::NWG_ShlImm_Add_Load32, IROp::NWG_Add_Store32 }, 4, &ThreadedFused<IROp::NWG_Add_Store32, IROp::Load32, IROp::NWG_ShlImm_Add_Load32, IROp::NWG_Add_Store32> },
	{ { IROp::OrConst, IROp::ShlImm, IROp::OrConst }, 3, &ThreadedFused<IROp::OrConst, IROp::ShlImm, IROp::OrConst> },
	{ { IROp::Load32, IROp::OptAndConst, IROp::ShrImm, IROp::OptAndConst }, 4, &ThreadedFused<IROp::Load32, IROp::OptAndConst, IROp::ShrImm, IROp::OptAndConst> },
	{ { IROp::Mov, IROp::NWG_SetConst_SetConst_Exit }, 2, &ThreadedFused<IROp::Mov, IROp::NWG_SetConst_SetConst_Exit> },
	{ { IROp::OptAndConst, IROp::OptAddConst }, 2, &ThreadedFused<IROp::OptAndConst, IROp::OptAddConst> },
	{ { IROp::FAdd, IROp::AndConst, IROp::SetConst, IROp::ExitToReg }, 4, &ThreadedFused<IROp::FAdd, IROp::AndConst, IROp::SetConst, IROp::ExitToReg> },
	{ { IROp::ShlImm, IROp::AddConst, IROp::LoadFloat, IROp::SetConstF }, 4, &ThreadedFused<IROp::ShlImm, IROp::AddConst, IROp::LoadFloat, IROp::SetConstF> },
	{ { IROp::SltConst, IROp::ExitToConstIfEq, IROp::SltConst, IROp::ExitToConst }, 4, &ThreadedFused<IROp::SltConst, IROp::ExitToConstIfEq, IROp::SltConst, IROp::ExitToConst> },
	{ { IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32x2 }, 3, &ThreadedFused<IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32x2> },
	{ { IROp::NWG_Mov_Store32, IROp::NWStore32Load32 }, 2, &ThreadedFused<IROp::NWG_Mov_Store32, IROp::NWStore32Load32> },
	{ { IROp::Load16, IROp::ExitToConst }, 2, &ThreadedFused<IROp::Load16, IROp::ExitToConst> },
	{ { IROp::Load32, IROp::Load16 }, 2, &ThreadedFused<IROp::Load32, IROp::Load16> },
	{ { IROp::OrConst, IROp::OptAddConst }, 2, &ThreadedFused<IROp::OrConst, IROp::OptAddConst> },
	{ { IROp::NWDcMov, IROp::ExitToConstIfEq }, 2, &ThreadedFused<IROp::NWDcMov, IROp::ExitToConstIfEq> },
	{ { IROp::NWDcLoad32, IROp::ExitToConstIfEq }, 2, &ThreadedFused<IROp::NWDcLoad32, IROp::ExitToConstIfEq> },
	{ { IROp::Vec4VfpuMultiDot, IROp::OptAddConst, IROp::OptAddConst, IROp::ExitToConstIfGtZ }, 4, &ThreadedFused<IROp::Vec4VfpuMultiDot, IROp::OptAddConst, IROp::OptAddConst, IROp::ExitToConstIfGtZ> },
	{ { IROp::FNeg, IROp::FMov }, 2, &ThreadedFused<IROp::FNeg, IROp::FMov> },
	{ { IROp::NWStore32Load32, IROp::Sub, IROp::Mult, IROp::MfLo }, 4, &ThreadedFused<IROp::NWStore32Load32, IROp::Sub, IROp::Mult, IROp::MfLo> },
	{ { IROp::NWLoad32x2, IROp::Sub, IROp::Mult, IROp::MfLo }, 4, &ThreadedFused<IROp::NWLoad32x2, IROp::Sub, IROp::Mult, IROp::MfLo> },
	{ { IROp::Mult, IROp::MfLo, IROp::Sub, IROp::ExitToConstIfGeZ }, 4, &ThreadedFused<IROp::Mult, IROp::MfLo, IROp::Sub, IROp::ExitToConstIfGeZ> },
	{ { IROp::Add, IROp::Mult, IROp::MfLo, IROp::Add }, 4, &ThreadedFused<IROp::Add, IROp::Mult, IROp::MfLo, IROp::Add> },
	{ { IROp::Store32, IROp::Load16Ext, IROp::NWG_ShlImm_Add, IROp::Load16Ext }, 4, &ThreadedFused<IROp::Store32, IROp::Load16Ext, IROp::NWG_ShlImm_Add, IROp::Load16Ext> },
	{ { IROp::Load32, IROp::NWG_Store32_OptAddConst }, 2, &ThreadedFused<IROp::Load32, IROp::NWG_Store32_OptAddConst> },
	{ { IROp::NWDcOptAddConst, IROp::ExitToConstIfEq, IROp::Load8, IROp::NWDcSetConst }, 4, &ThreadedFused<IROp::NWDcOptAddConst, IROp::ExitToConstIfEq, IROp::Load8, IROp::NWDcSetConst> },
	{ { IROp::MfLo, IROp::MfHi }, 2, &ThreadedFused<IROp::MfLo, IROp::MfHi> },
	{ { IROp::NWDcSetConstx2, IROp::NWG_SetConst_SetConst_Exit }, 2, &ThreadedFused<IROp::NWDcSetConstx2, IROp::NWG_SetConst_SetConst_Exit> },
	{ { IROp::NWDcLoad32, IROp::NWSetConstExit }, 2, &ThreadedFused<IROp::NWDcLoad32, IROp::NWSetConstExit> },
	{ { IROp::FMul, IROp::FSub }, 2, &ThreadedFused<IROp::FMul, IROp::FSub> },
	{ { IROp::NWSetConstx2, IROp::ExitToConstIfLeZ, IROp::Load32, IROp::Sub }, 4, &ThreadedFused<IROp::NWSetConstx2, IROp::ExitToConstIfLeZ, IROp::Load32, IROp::Sub> },
	{ { IROp::Slt, IROp::NWDcSetConstx2, IROp::NWG_ExitIfNeq_Load32, IROp::Store32 }, 4, &ThreadedFused<IROp::Slt, IROp::NWDcSetConstx2, IROp::NWG_ExitIfNeq_Load32, IROp::Store32> },
	{ { IROp::NWG_Add_Store32, IROp::Mov, IROp::NWLoad32AddConst, IROp::NWJrRa }, 4, &ThreadedFused<IROp::NWG_Add_Store32, IROp::Mov, IROp::NWLoad32AddConst, IROp::NWJrRa> },
	{ { IROp::Store32, IROp::AddConst, IROp::OptAndConst, IROp::NWG_Store32_Mov }, 4, &ThreadedFused<IROp::Store32, IROp::AddConst, IROp::OptAndConst, IROp::NWG_Store32_Mov> },
	{ { IROp::ShrImm, IROp::OptOrConst, IROp::NWStore32Load32, IROp::ShrImm }, 4, &ThreadedFused<IROp::ShrImm, IROp::OptOrConst, IROp::NWStore32Load32, IROp::ShrImm> },
	{ { IROp::XorConst, IROp::OptFCvtSWFromGPR }, 2, &ThreadedFused<IROp::XorConst, IROp::OptFCvtSWFromGPR> },
	{ { IROp::Mov, IROp::NWG_ExitIfEq_Mov }, 2, &ThreadedFused<IROp::Mov, IROp::NWG_ExitIfEq_Mov> },
	{ { IROp::OptAddConst, IROp::OptAddConst, IROp::OptAddConst }, 3, &ThreadedFused<IROp::OptAddConst, IROp::OptAddConst, IROp::OptAddConst> },
	{ { IROp::And, IROp::NWG_ExitIfEq_Load32 }, 2, &ThreadedFused<IROp::And, IROp::NWG_ExitIfEq_Load32> },
	{ { IROp::NWLoadFloatx2, IROp::NWG_OptAddConst_AndConst_ExitToReg }, 2, &ThreadedFused<IROp::NWLoadFloatx2, IROp::NWG_OptAddConst_AndConst_ExitToReg> },
	{ { IROp::OptAddConst, IROp::NWG_OptAddConst_Store32 }, 2, &ThreadedFused<IROp::OptAddConst, IROp::NWG_OptAddConst_Store32> },
	{ { IROp::ExitToConstIfNeq, IROp::NWLoadFloatx2 }, 2, &ThreadedFused<IROp::ExitToConstIfNeq, IROp::NWLoadFloatx2> },
	{ { IROp::FpCondToReg, IROp::Store32 }, 2, &ThreadedFused<IROp::FpCondToReg, IROp::Store32> },
	{ { IROp::NWDcLoad32, IROp::NWG_AddConst_Load32 }, 2, &ThreadedFused<IROp::NWDcLoad32, IROp::NWG_AddConst_Load32> },
	{ { IROp::NWDcMov, IROp::AndConst }, 2, &ThreadedFused<IROp::NWDcMov, IROp::AndConst> },
	{ { IROp::NWG_Dc_OptAddConst_Store32, IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32 }, 4, &ThreadedFused<IROp::NWG_Dc_OptAddConst_Store32, IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32> },
	{ { IROp::NWDcLoad32, IROp::NWG_Add_Load32 }, 2, &ThreadedFused<IROp::NWDcLoad32, IROp::NWG_Add_Load32> },
	{ { IROp::NWG_Dc_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::Load32 }, 3, &ThreadedFused<IROp::NWG_Dc_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::Load32> },
	{ { IROp::Add, IROp::ExitToConstIfEq }, 2, &ThreadedFused<IROp::Add, IROp::ExitToConstIfEq> },
	{ { IROp::NWDcOptAddConst, IROp::AndConst }, 2, &ThreadedFused<IROp::NWDcOptAddConst, IROp::AndConst> },
	{ { IROp::NWDcMov, IROp::OptAndConst }, 2, &ThreadedFused<IROp::NWDcMov, IROp::OptAndConst> },
	{ { IROp::FpCondToReg, IROp::NWSetConstExitIfEq }, 2, &ThreadedFused<IROp::FpCondToReg, IROp::NWSetConstExitIfEq> },
	{ { IROp::Add, IROp::Load16Ext }, 2, &ThreadedFused<IROp::Add, IROp::Load16Ext> },
	{ { IROp::NWDcSetConstx2, IROp::OptExitToConstIfNeqElse }, 2, &ThreadedFused<IROp::NWDcSetConstx2, IROp::OptExitToConstIfNeqElse> },
	{ { IROp::Load32, IROp::ShrImm }, 2, &ThreadedFused<IROp::Load32, IROp::ShrImm> },
	{ { IROp::NWG_Store32_OptAddConst, IROp::NWLoad32AddConst }, 2, &ThreadedFused<IROp::NWG_Store32_OptAddConst, IROp::NWLoad32AddConst> },
	{ { IROp::NWDcSetConstx2, IROp::NWSetConstExitIfNeq }, 2, &ThreadedFused<IROp::NWDcSetConstx2, IROp::NWSetConstExitIfNeq> },
	{ { IROp::NWStore32Load32, IROp::ShrImm, IROp::OptOrConst, IROp::NWStore32Load32 }, 4, &ThreadedFused<IROp::NWStore32Load32, IROp::ShrImm, IROp::OptOrConst, IROp::NWStore32Load32> },
	{ { IROp::SetConst, IROp::Shl }, 2, &ThreadedFused<IROp::SetConst, IROp::Shl> },
	{ { IROp::OptAndConst, IROp::NWG_Dc_SetConst_ExitIfEq }, 2, &ThreadedFused<IROp::OptAndConst, IROp::NWG_Dc_SetConst_ExitIfEq> },
	{ { IROp::ShlImm, IROp::OptOrConst }, 2, &ThreadedFused<IROp::ShlImm, IROp::OptOrConst> },
	{ { IROp::NWG_Dc_OptAddConst_Store32, IROp::NWG_Store32_Mov }, 2, &ThreadedFused<IROp::NWG_Dc_OptAddConst_Store32, IROp::NWG_Store32_Mov> },
	{ { IROp::AndConst, IROp::OptAndConst }, 2, &ThreadedFused<IROp::AndConst, IROp::OptAndConst> },
	{ { IROp::NWDcMov, IROp::Load32 }, 2, &ThreadedFused<IROp::NWDcMov, IROp::Load32> },
	{ { IROp::NWG_Add_Store32, IROp::Slt, IROp::Store32 }, 3, &ThreadedFused<IROp::NWG_Add_Store32, IROp::Slt, IROp::Store32> },
	{ { IROp::Slt, IROp::Add }, 2, &ThreadedFused<IROp::Slt, IROp::Add> },
	{ { IROp::ExitToConstIfEq, IROp::Sub }, 2, &ThreadedFused<IROp::ExitToConstIfEq, IROp::Sub> },
	{ { IROp::StoreFloat, IROp::OptAddConst, IROp::StoreFloat, IROp::OptAddConst }, 4, &ThreadedFused<IROp::StoreFloat, IROp::OptAddConst, IROp::StoreFloat, IROp::OptAddConst> },
	{ { IROp::Mov, IROp::NWG_ExitIfEq_Load32 }, 2, &ThreadedFused<IROp::Mov, IROp::NWG_ExitIfEq_Load32> },
	{ { IROp::OptAndConst, IROp::NWG_SetConst_SetConst_ExitIfEq }, 2, &ThreadedFused<IROp::OptAndConst, IROp::NWG_SetConst_SetConst_ExitIfEq> },
	{ { IROp::NWDcMov, IROp::NWG_SetConst_SetConst_Exit }, 2, &ThreadedFused<IROp::NWDcMov, IROp::NWG_SetConst_SetConst_Exit> },
	{ { IROp::Store8, IROp::SltU }, 2, &ThreadedFused<IROp::Store8, IROp::SltU> },
	{ { IROp::Mov, IROp::NWG_ExitIfNeq_Load32 }, 2, &ThreadedFused<IROp::Mov, IROp::NWG_ExitIfNeq_Load32> },
	{ { IROp::NWDcMov, IROp::ExitToConst }, 2, &ThreadedFused<IROp::NWDcMov, IROp::ExitToConst> },
	{ { IROp::And, IROp::And }, 2, &ThreadedFused<IROp::And, IROp::And> },
	{ { IROp::Sub, IROp::SltConst }, 2, &ThreadedFused<IROp::Sub, IROp::SltConst> },
	{ { IROp::Load32, IROp::OptOrConst }, 2, &ThreadedFused<IROp::Load32, IROp::OptOrConst> },
	{ { IROp::SetConst, IROp::Store16 }, 2, &ThreadedFused<IROp::SetConst, IROp::Store16> },
	{ { IROp::ShlImm, IROp::ShlImm, IROp::Sub }, 3, &ThreadedFused<IROp::ShlImm, IROp::ShlImm, IROp::Sub> },
	{ { IROp::Store32, IROp::NWSetConstExitIfEq }, 2, &ThreadedFused<IROp::Store32, IROp::NWSetConstExitIfEq> },
	{ { IROp::FSub, IROp::FSub, IROp::FSub }, 3, &ThreadedFused<IROp::FSub, IROp::FSub, IROp::FSub> },
	{ { IROp::AddConst, IROp::Store32, IROp::AddConst }, 3, &ThreadedFused<IROp::AddConst, IROp::Store32, IROp::AddConst> },
	{ { IROp::FMovToGPR, IROp::Store32 }, 2, &ThreadedFused<IROp::FMovToGPR, IROp::Store32> },
	{ { IROp::NWG_LoadFloat_LoadFloat_LoadFloat, IROp::NWLoadFloatx2 }, 2, &ThreadedFused<IROp::NWG_LoadFloat_LoadFloat_LoadFloat, IROp::NWLoadFloatx2> },
	{ { IROp::NWDcExitIfEq, IROp::Load8 }, 2, &ThreadedFused<IROp::NWDcExitIfEq, IROp::Load8> },
	{ { IROp::NWStoreFloatx2, IROp::NWStoreFloatx2, IROp::NWStoreFloatx2, IROp::NWStoreFloatx2 }, 4, &ThreadedFused<IROp::NWStoreFloatx2, IROp::NWStoreFloatx2, IROp::NWStoreFloatx2, IROp::NWStoreFloatx2> },
	{ { IROp::OptAddConst, IROp::NWDcExitIfEq }, 2, &ThreadedFused<IROp::OptAddConst, IROp::NWDcExitIfEq> },
	{ { IROp::AndConst, IROp::Add }, 2, &ThreadedFused<IROp::AndConst, IROp::Add> },
	{ { IROp::FMov, IROp::SetConstF }, 2, &ThreadedFused<IROp::FMov, IROp::SetConstF> },
	{ { IROp::ShlImm, IROp::NWG_ShlImm_Add }, 2, &ThreadedFused<IROp::ShlImm, IROp::NWG_ShlImm_Add> },
	{ { IROp::Store32, IROp::Load8 }, 2, &ThreadedFused<IROp::Store32, IROp::Load8> },
	{ { IROp::NWSetConstStore32, IROp::NWSetConstStore32, IROp::NWSetConstStore32, IROp::NWSetConstStore32 }, 4, &ThreadedFused<IROp::NWSetConstStore32, IROp::NWSetConstStore32, IROp::NWSetConstStore32, IROp::NWSetConstStore32> },
	{ { IROp::Or, IROp::AndConst }, 2, &ThreadedFused<IROp::Or, IROp::AndConst> },
	{ { IROp::OptAddConst, IROp::OptAddConst, IROp::ExitToConstIfGtZ }, 3, &ThreadedFused<IROp::OptAddConst, IROp::OptAddConst, IROp::ExitToConstIfGtZ> },
	{ { IROp::OptAddConst, IROp::Store16 }, 2, &ThreadedFused<IROp::OptAddConst, IROp::Store16> },
	{ { IROp::NWG_Store32_OptAddConst, IROp::Load32 }, 2, &ThreadedFused<IROp::NWG_Store32_OptAddConst, IROp::Load32> },
	{ { IROp::FMul, IROp::FMul, IROp::FMul }, 3, &ThreadedFused<IROp::FMul, IROp::FMul, IROp::FMul> },
	{ { IROp::NWDcMov, IROp::AddConst }, 2, &ThreadedFused<IROp::NWDcMov, IROp::AddConst> },
	{ { IROp::LoadFloat, IROp::FSub }, 2, &ThreadedFused<IROp::LoadFloat, IROp::FSub> },
	{ { IROp::NWLoad32x2, IROp::AddConst }, 2, &ThreadedFused<IROp::NWLoad32x2, IROp::AddConst> },
	{ { IROp::FMov, IROp::FNeg }, 2, &ThreadedFused<IROp::FMov, IROp::FNeg> },
	{ { IROp::FSub, IROp::LoadFloat }, 2, &ThreadedFused<IROp::FSub, IROp::LoadFloat> },
	{ { IROp::NWDcSetConst, IROp::NWG_ExitIfNeq_Load32 }, 2, &ThreadedFused<IROp::NWDcSetConst, IROp::NWG_ExitIfNeq_Load32> },
	{ { IROp::NWStore32Load32, IROp::NWLoad32x2 }, 2, &ThreadedFused<IROp::NWStore32Load32, IROp::NWLoad32x2> },
	{ { IROp::Load32, IROp::Load8 }, 2, &ThreadedFused<IROp::Load32, IROp::Load8> },
	{ { IROp::NWDcLoad32, IROp::Add }, 2, &ThreadedFused<IROp::NWDcLoad32, IROp::Add> },
	{ { IROp::Shl, IROp::And }, 2, &ThreadedFused<IROp::Shl, IROp::And> },
	{ { IROp::NWDcOptAddConst, IROp::Slt, IROp::OptAddConst }, 3, &ThreadedFused<IROp::NWDcOptAddConst, IROp::Slt, IROp::OptAddConst> },
	{ { IROp::Mult, IROp::MfLo, IROp::SarImm, IROp::Store16 }, 4, &ThreadedFused<IROp::Mult, IROp::MfLo, IROp::SarImm, IROp::Store16> },
	{ { IROp::MfLo, IROp::SarImm, IROp::Store16, IROp::OptAddConst }, 4, &ThreadedFused<IROp::MfLo, IROp::SarImm, IROp::Store16, IROp::OptAddConst> },
	{ { IROp::NWDcMov, IROp::NWG_Load32_Load32_Load32_Load32 }, 2, &ThreadedFused<IROp::NWDcMov, IROp::NWG_Load32_Load32_Load32_Load32> },
	{ { IROp::NWDcLoad32, IROp::ExitToConstIfNeq }, 2, &ThreadedFused<IROp::NWDcLoad32, IROp::ExitToConstIfNeq> },
	{ { IROp::Add, IROp::Load16 }, 2, &ThreadedFused<IROp::Add, IROp::Load16> },
	{ { IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32 }, 4, &ThreadedFused<IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32> },
	{ { IROp::Load8, IROp::Load32 }, 2, &ThreadedFused<IROp::Load8, IROp::Load32> },
	{ { IROp::NWDcLoad32, IROp::OptAndConst }, 2, &ThreadedFused<IROp::NWDcLoad32, IROp::OptAndConst> },
	{ { IROp::AddConst, IROp::NWG_Mov_Store32 }, 2, &ThreadedFused<IROp::AddConst, IROp::NWG_Mov_Store32> },
	{ { IROp::AddConst, IROp::NWMovx2 }, 2, &ThreadedFused<IROp::AddConst, IROp::NWMovx2> },
	{ { IROp::NWG_Dc_OptAddConst_Store32, IROp::Mov }, 2, &ThreadedFused<IROp::NWG_Dc_OptAddConst_Store32, IROp::Mov> },
	{ { IROp::SltUConst, IROp::NWSetConstExitIfEq }, 2, &ThreadedFused<IROp::SltUConst, IROp::NWSetConstExitIfEq> },
	{ { IROp::ExitToConstIfEq, IROp::SltConst }, 2, &ThreadedFused<IROp::ExitToConstIfEq, IROp::SltConst> },
	{ { IROp::Mov, IROp::ExitToConstIfNeq }, 2, &ThreadedFused<IROp::Mov, IROp::ExitToConstIfNeq> },
	{ { IROp::StoreFloat, IROp::NWStore32x3 }, 2, &ThreadedFused<IROp::StoreFloat, IROp::NWStore32x3> },
	{ { IROp::Load32, IROp::AddConst, IROp::NWStore32x2 }, 3, &ThreadedFused<IROp::Load32, IROp::AddConst, IROp::NWStore32x2> },
	{ { IROp::Or, IROp::OptOrConst }, 2, &ThreadedFused<IROp::Or, IROp::OptOrConst> },
	{ { IROp::OptAddConst, IROp::ShrImm }, 2, &ThreadedFused<IROp::OptAddConst, IROp::ShrImm> },
	{ { IROp::NWLoad32x2, IROp::ShlImm }, 2, &ThreadedFused<IROp::NWLoad32x2, IROp::ShlImm> },
	{ { IROp::Or, IROp::NWStore32Load32 }, 2, &ThreadedFused<IROp::Or, IROp::NWStore32Load32> },
	{ { IROp::ShrImm, IROp::OptOrConst, IROp::NWStore32Load32 }, 3, &ThreadedFused<IROp::ShrImm, IROp::OptOrConst, IROp::NWStore32Load32> },
	{ { IROp::SltConst, IROp::NWDcSetConst }, 2, &ThreadedFused<IROp::SltConst, IROp::NWDcSetConst> },
	{ { IROp::SltConst, IROp::Add }, 2, &ThreadedFused<IROp::SltConst, IROp::Add> },
	{ { IROp::Add, IROp::ExitToConstIfNeq }, 2, &ThreadedFused<IROp::Add, IROp::ExitToConstIfNeq> },
	{ { IROp::OrConst, IROp::OrConst, IROp::NWSetConstx2 }, 3, &ThreadedFused<IROp::OrConst, IROp::OrConst, IROp::NWSetConstx2> },
	{ { IROp::ShlImm, IROp::AndConst, IROp::OrConst, IROp::OrConst }, 4, &ThreadedFused<IROp::ShlImm, IROp::AndConst, IROp::OrConst, IROp::OrConst> },
	{ { IROp::FpCondToReg, IROp::Load32 }, 2, &ThreadedFused<IROp::FpCondToReg, IROp::Load32> },
	{ { IROp::NWG_Store32_OptAddConst, IROp::NWG_OptAddConst_Store32, IROp::NWStore32x2 }, 3, &ThreadedFused<IROp::NWG_Store32_OptAddConst, IROp::NWG_OptAddConst_Store32, IROp::NWStore32x2> },
	{ { IROp::AddConst, IROp::ShlImm }, 2, &ThreadedFused<IROp::AddConst, IROp::ShlImm> },
	{ { IROp::StoreFloat, IROp::Store16 }, 2, &ThreadedFused<IROp::StoreFloat, IROp::Store16> },
	{ { IROp::FMul, IROp::LoadFloat }, 2, &ThreadedFused<IROp::FMul, IROp::LoadFloat> },
	{ { IROp::LoadFloat, IROp::StoreFloat, IROp::LoadFloat, IROp::StoreFloat }, 4, &ThreadedFused<IROp::LoadFloat, IROp::StoreFloat, IROp::LoadFloat, IROp::StoreFloat> },
	{ { IROp::LoadFloat, IROp::FCmp, IROp::FpCondToReg }, 3, &ThreadedFused<IROp::LoadFloat, IROp::FCmp, IROp::FpCondToReg> },
	{ { IROp::Mov, IROp::NWSetConstx2 }, 2, &ThreadedFused<IROp::Mov, IROp::NWSetConstx2> },
	{ { IROp::AddConst, IROp::NWSetConstStore32 }, 2, &ThreadedFused<IROp::AddConst, IROp::NWSetConstStore32> },
	{ { IROp::AndConst, IROp::ExitToConstIfNeq }, 2, &ThreadedFused<IROp::AndConst, IROp::ExitToConstIfNeq> },
	{ { IROp::NWDcLoad32, IROp::AndConst }, 2, &ThreadedFused<IROp::NWDcLoad32, IROp::AndConst> },
	{ { IROp::StoreFloat, IROp::Mov }, 2, &ThreadedFused<IROp::StoreFloat, IROp::Mov> },
	{ { IROp::NWG_ExitIfEq_Load32, IROp::Load32 }, 2, &ThreadedFused<IROp::NWG_ExitIfEq_Load32, IROp::Load32> },
	{ { IROp::Store16, IROp::SltConst }, 2, &ThreadedFused<IROp::Store16, IROp::SltConst> },
	{ { IROp::SetConst, IROp::Load32Right, IROp::SetConst, IROp::Load32Right }, 4, &ThreadedFused<IROp::SetConst, IROp::Load32Right, IROp::SetConst, IROp::Load32Right> },
	{ { IROp::NWStore32Load32, IROp::Load32 }, 2, &ThreadedFused<IROp::NWStore32Load32, IROp::Load32> },
	{ { IROp::NWSetConstStore32, IROp::AddConst }, 2, &ThreadedFused<IROp::NWSetConstStore32, IROp::AddConst> },
	{ { IROp::Slt, IROp::NWSetConstExitIfEq }, 2, &ThreadedFused<IROp::Slt, IROp::NWSetConstExitIfEq> },
	{ { IROp::Store32, IROp::ShrImm }, 2, &ThreadedFused<IROp::Store32, IROp::ShrImm> },
	{ { IROp::NWG_ExitIfEq_Mov, IROp::NWG_Load32_Load32_Load32_Load32 }, 2, &ThreadedFused<IROp::NWG_ExitIfEq_Mov, IROp::NWG_Load32_Load32_Load32_Load32> },
	{ { IROp::Load32, IROp::ExitToConstIfNeq }, 2, &ThreadedFused<IROp::Load32, IROp::ExitToConstIfNeq> },
	{ { IROp::Store32, IROp::NWG_Add_Store32 }, 2, &ThreadedFused<IROp::Store32, IROp::NWG_Add_Store32> },
	{ { IROp::NWLoadFloatx2, IROp::FMul }, 2, &ThreadedFused<IROp::NWLoadFloatx2, IROp::FMul> },
	{ { IROp::FMovToGPR, IROp::OptAndConst }, 2, &ThreadedFused<IROp::FMovToGPR, IROp::OptAndConst> },
	{ { IROp::NWLoad32x2, IROp::NWG_ShlImm_Add }, 2, &ThreadedFused<IROp::NWLoad32x2, IROp::NWG_ShlImm_Add> },
	{ { IROp::SltU, IROp::Mov }, 2, &ThreadedFused<IROp::SltU, IROp::Mov> },
	{ { IROp::SetConst, IROp::OptExitToConstIfNeqElse }, 2, &ThreadedFused<IROp::SetConst, IROp::OptExitToConstIfNeqElse> },
	{ { IROp::Vec4Pack31To8, IROp::FMovToGPR }, 2, &ThreadedFused<IROp::Vec4Pack31To8, IROp::FMovToGPR> },
	{ { IROp::NWDcOptAddConst, IROp::NWMovx2 }, 2, &ThreadedFused<IROp::NWDcOptAddConst, IROp::NWMovx2> },
	{ { IROp::OptAndConst, IROp::NWDcExitIfNeq }, 2, &ThreadedFused<IROp::OptAndConst, IROp::NWDcExitIfNeq> },
	{ { IROp::Load32Right, IROp::Load32Right }, 2, &ThreadedFused<IROp::Load32Right, IROp::Load32Right> },
	{ { IROp::NWStore32Load32, IROp::NWStore32Load32, IROp::NWStore32Load32, IROp::NWStore32Load32 }, 4, &ThreadedFused<IROp::NWStore32Load32, IROp::NWStore32Load32, IROp::NWStore32Load32, IROp::NWStore32Load32> },
	{ { IROp::OptAddConst, IROp::Store8 }, 2, &ThreadedFused<IROp::OptAddConst, IROp::Store8> },
	{ { IROp::NWG_Dc_OptAddConst_Store32, IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32 }, 3, &ThreadedFused<IROp::NWG_Dc_OptAddConst_Store32, IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32> },
	{ { IROp::Store16, IROp::Load16Ext }, 2, &ThreadedFused<IROp::Store16, IROp::Load16Ext> },
	{ { IROp::NWG_Dc_OptAddConst_Store32, IROp::OptAddConst }, 2, &ThreadedFused<IROp::NWG_Dc_OptAddConst_Store32, IROp::OptAddConst> },
	{ { IROp::XorConst, IROp::OptAndConst }, 2, &ThreadedFused<IROp::XorConst, IROp::OptAndConst> },
	{ { IROp::Load8Ext, IROp::Mov }, 2, &ThreadedFused<IROp::Load8Ext, IROp::Mov> },
	{ { IROp::OptAndConst, IROp::Load32 }, 2, &ThreadedFused<IROp::OptAndConst, IROp::Load32> },
	{ { IROp::OptAddConst, IROp::NWG_ExitIfNeq_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32 }, 4, &ThreadedFused<IROp::OptAddConst, IROp::NWG_ExitIfNeq_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32> },
	{ { IROp::NWG_AddConst_Load32, IROp::NWLoad32x2 }, 2, &ThreadedFused<IROp::NWG_AddConst_Load32, IROp::NWLoad32x2> },
	{ { IROp::Store8, IROp::Load32 }, 2, &ThreadedFused<IROp::Store8, IROp::Load32> },
	{ { IROp::Load16, IROp::Load32 }, 2, &ThreadedFused<IROp::Load16, IROp::Load32> },
	{ { IROp::Load32, IROp::NWStore32x3 }, 2, &ThreadedFused<IROp::Load32, IROp::NWStore32x3> },
	{ { IROp::ExitToConstIfEq, IROp::Add }, 2, &ThreadedFused<IROp::ExitToConstIfEq, IROp::Add> },
	{ { IROp::NWG_ShlImm_Add, IROp::Store32 }, 2, &ThreadedFused<IROp::NWG_ShlImm_Add, IROp::Store32> },
	{ { IROp::Sub, IROp::ShlImm }, 2, &ThreadedFused<IROp::Sub, IROp::ShlImm> },
	{ { IROp::ShlImm, IROp::Store32 }, 2, &ThreadedFused<IROp::ShlImm, IROp::Store32> },
	{ { IROp::Load32, IROp::NWG_Store32_Mov }, 2, &ThreadedFused<IROp::Load32, IROp::NWG_Store32_Mov> },
	{ { IROp::Mult, IROp::MfLo, IROp::SltU, IROp::SarImm }, 4, &ThreadedFused<IROp::Mult, IROp::MfLo, IROp::SltU, IROp::SarImm> },
	{ { IROp::LoadVec4, IROp::LoadVec4, IROp::LoadVec4 }, 3, &ThreadedFused<IROp::LoadVec4, IROp::LoadVec4, IROp::LoadVec4> },
	{ { IROp::NWDcMov, IROp::OptAddConst }, 2, &ThreadedFused<IROp::NWDcMov, IROp::OptAddConst> },
	{ { IROp::NWG_Dc_OptAddConst_Store32, IROp::NWStore32x3 }, 2, &ThreadedFused<IROp::NWG_Dc_OptAddConst_Store32, IROp::NWStore32x3> },
	{ { IROp::NWG_Mov_Store32, IROp::Mov }, 2, &ThreadedFused<IROp::NWG_Mov_Store32, IROp::Mov> },
	{ { IROp::Slt, IROp::OptAddConst, IROp::ExitToConstIfNeq }, 3, &ThreadedFused<IROp::Slt, IROp::OptAddConst, IROp::ExitToConstIfNeq> },
	{ { IROp::Mov, IROp::Slt }, 2, &ThreadedFused<IROp::Mov, IROp::Slt> },
	{ { IROp::NWLoad32x2, IROp::Sub }, 2, &ThreadedFused<IROp::NWLoad32x2, IROp::Sub> },
	{ { IROp::NWDcMov, IROp::LoadVec4 }, 2, &ThreadedFused<IROp::NWDcMov, IROp::LoadVec4> },
	{ { IROp::AndConst, IROp::NWG_ExitIfEq_Load32 }, 2, &ThreadedFused<IROp::AndConst, IROp::NWG_ExitIfEq_Load32> },
	{ { IROp::NWDcLoadFloat, IROp::StoreFloat }, 2, &ThreadedFused<IROp::NWDcLoadFloat, IROp::StoreFloat> },
	{ { IROp::FRound, IROp::FRound, IROp::FRound, IROp::FRound }, 4, &ThreadedFused<IROp::FRound, IROp::FRound, IROp::FRound, IROp::FRound> },
	{ { IROp::Vec2Unpack16To32, IROp::Vec2Unpack16To32, IROp::Vec2Unpack16To32, IROp::Vec2Unpack16To32 }, 4, &ThreadedFused<IROp::Vec2Unpack16To32, IROp::Vec2Unpack16To32, IROp::Vec2Unpack16To32, IROp::Vec2Unpack16To32> },
	{ { IROp::FAdd, IROp::FMul }, 2, &ThreadedFused<IROp::FAdd, IROp::FMul> },
	{ { IROp::NWDcLoadFloat, IROp::LoadFloat, IROp::FCmp, IROp::FpCondToReg }, 4, &ThreadedFused<IROp::NWDcLoadFloat, IROp::LoadFloat, IROp::FCmp, IROp::FpCondToReg> },
	{ { IROp::FAdd, IROp::LoadFloat }, 2, &ThreadedFused<IROp::FAdd, IROp::LoadFloat> },
	{ { IROp::NWDcOptAddConst, IROp::Slt, IROp::OptAddConst, IROp::ExitToConstIfNeq }, 4, &ThreadedFused<IROp::NWDcOptAddConst, IROp::Slt, IROp::OptAddConst, IROp::ExitToConstIfNeq> },
	{ { IROp::NWStore32x3, IROp::NWLoad32x3 }, 2, &ThreadedFused<IROp::NWStore32x3, IROp::NWLoad32x3> },
	{ { IROp::NWLoad32x2, IROp::Mov }, 2, &ThreadedFused<IROp::NWLoad32x2, IROp::Mov> },
	{ { IROp::ExitToConstIfEq, IROp::Or }, 2, &ThreadedFused<IROp::ExitToConstIfEq, IROp::Or> },
	{ { IROp::NWStoreFloatx2, IROp::NWStoreFloatx2, IROp::NWStoreFloatx2 }, 3, &ThreadedFused<IROp::NWStoreFloatx2, IROp::NWStoreFloatx2, IROp::NWStoreFloatx2> },
	{ { IROp::Load16, IROp::ExitToConstIfEq }, 2, &ThreadedFused<IROp::Load16, IROp::ExitToConstIfEq> },
	{ { IROp::Mov, IROp::StoreFloat }, 2, &ThreadedFused<IROp::Mov, IROp::StoreFloat> },
	{ { IROp::Sub, IROp::SarImm }, 2, &ThreadedFused<IROp::Sub, IROp::SarImm> },
	{ { IROp::NWG_ShlImm_Add_LoadFloat, IROp::FCmp }, 2, &ThreadedFused<IROp::NWG_ShlImm_Add_LoadFloat, IROp::FCmp> },
	{ { IROp::Mov, IROp::NWG_Dc_SetConst_ExitIfEq }, 2, &ThreadedFused<IROp::Mov, IROp::NWG_Dc_SetConst_ExitIfEq> },
	{ { IROp::Mov, IROp::OptAndConst }, 2, &ThreadedFused<IROp::Mov, IROp::OptAndConst> },
	{ { IROp::Store32, IROp::LoadFloat, IROp::StoreFloat, IROp::OptFMovToGPRShr8 }, 4, &ThreadedFused<IROp::Store32, IROp::LoadFloat, IROp::StoreFloat, IROp::OptFMovToGPRShr8> },
	{ { IROp::NWDcOptAddConst, IROp::NWG_ExitIfNeq_Load32 }, 2, &ThreadedFused<IROp::NWDcOptAddConst, IROp::NWG_ExitIfNeq_Load32> },
	{ { IROp::Load32, IROp::NWDcExitIfNeq, IROp::NWG_Load32_Exit }, 3, &ThreadedFused<IROp::Load32, IROp::NWDcExitIfNeq, IROp::NWG_Load32_Exit> },
	{ { IROp::ExitToConstIfEq, IROp::NWDcSetConstx2, IROp::ExitToConstIfEq, IROp::NWDcSetConstx2 }, 4, &ThreadedFused<IROp::ExitToConstIfEq, IROp::NWDcSetConstx2, IROp::ExitToConstIfEq, IROp::NWDcSetConstx2> },
	{ { IROp::SltU, IROp::Load16 }, 2, &ThreadedFused<IROp::SltU, IROp::Load16> },
	{ { IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32, IROp::NWStore32x3 }, 3, &ThreadedFused<IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32, IROp::NWStore32x3> },
	{ { IROp::OptAndConst, IROp::ShrImm, IROp::OptAndConst }, 3, &ThreadedFused<IROp::OptAndConst, IROp::ShrImm, IROp::OptAndConst> },
	{ { IROp::ShlImm, IROp::Store16 }, 2, &ThreadedFused<IROp::ShlImm, IROp::Store16> },
	{ { IROp::Store32, IROp::NWG_ExitIfNeq_Load32 }, 2, &ThreadedFused<IROp::Store32, IROp::NWG_ExitIfNeq_Load32> },
	{ { IROp::Load8, IROp::Mov }, 2, &ThreadedFused<IROp::Load8, IROp::Mov> },
	{ { IROp::NWDcOptAddConst, IROp::Load32 }, 2, &ThreadedFused<IROp::NWDcOptAddConst, IROp::Load32> },
	{ { IROp::FNeg, IROp::FNeg, IROp::FNeg, IROp::Vec4Slt }, 4, &ThreadedFused<IROp::FNeg, IROp::FNeg, IROp::FNeg, IROp::Vec4Slt> },
	{ { IROp::Load32, IROp::SltConst }, 2, &ThreadedFused<IROp::Load32, IROp::SltConst> },
	{ { IROp::Sub, IROp::OptAddConst }, 2, &ThreadedFused<IROp::Sub, IROp::OptAddConst> },
	{ { IROp::Load16Ext, IROp::Add }, 2, &ThreadedFused<IROp::Load16Ext, IROp::Add> },
	{ { IROp::OptAddConst, IROp::Slt, IROp::OptAddConst }, 3, &ThreadedFused<IROp::OptAddConst, IROp::Slt, IROp::OptAddConst> },
	{ { IROp::Load32, IROp::Sub }, 2, &ThreadedFused<IROp::Load32, IROp::Sub> },
	{ { IROp::Load8, IROp::ShlImm }, 2, &ThreadedFused<IROp::Load8, IROp::ShlImm> },
	{ { IROp::Load32Right, IROp::NWStore32x3 }, 2, &ThreadedFused<IROp::Load32Right, IROp::NWStore32x3> },
	{ { IROp::ShlImm, IROp::OptAddConst, IROp::Load32 }, 3, &ThreadedFused<IROp::ShlImm, IROp::OptAddConst, IROp::Load32> },
	{ { IROp::NWSetConstStore32, IROp::NWSetConstStore32, IROp::NWSetConstStore32 }, 3, &ThreadedFused<IROp::NWSetConstStore32, IROp::NWSetConstStore32, IROp::NWSetConstStore32> },
	{ { IROp::NWDcSetConstx2, IROp::NWG_ExitIfNeq_Load32 }, 2, &ThreadedFused<IROp::NWDcSetConstx2, IROp::NWG_ExitIfNeq_Load32> },
	{ { IROp::NWMovx2, IROp::Mov, IROp::NWSetConstExit }, 3, &ThreadedFused<IROp::NWMovx2, IROp::Mov, IROp::NWSetConstExit> },
	{ { IROp::OptAddConst, IROp::Mov }, 2, &ThreadedFused<IROp::OptAddConst, IROp::Mov> },
	{ { IROp::LoadFloat, IROp::StoreFloat, IROp::OptFMovToGPRShr8, IROp::Or }, 4, &ThreadedFused<IROp::LoadFloat, IROp::StoreFloat, IROp::OptFMovToGPRShr8, IROp::Or> },
	{ { IROp::OptFMovToGPRShr8, IROp::Or, IROp::Store32, IROp::LoadFloat }, 4, &ThreadedFused<IROp::OptFMovToGPRShr8, IROp::Or, IROp::Store32, IROp::LoadFloat> },
	{ { IROp::Or, IROp::Store32, IROp::LoadFloat, IROp::StoreFloat }, 4, &ThreadedFused<IROp::Or, IROp::Store32, IROp::LoadFloat, IROp::StoreFloat> },
	{ { IROp::StoreFloat, IROp::OptFMovToGPRShr8, IROp::Or, IROp::Store32 }, 4, &ThreadedFused<IROp::StoreFloat, IROp::OptFMovToGPRShr8, IROp::Or, IROp::Store32> },
	{ { IROp::NWG_FMov_FMov, IROp::FNeg }, 2, &ThreadedFused<IROp::NWG_FMov_FMov, IROp::FNeg> },
	{ { IROp::MfLo, IROp::SltU }, 2, &ThreadedFused<IROp::MfLo, IROp::SltU> },
	{ { IROp::NWDcSetConstx2, IROp::ExitToConstIfEq, IROp::NWDcSetConstx2 }, 3, &ThreadedFused<IROp::NWDcSetConstx2, IROp::ExitToConstIfEq, IROp::NWDcSetConstx2> },
	{ { IROp::FMov, IROp::Mov }, 2, &ThreadedFused<IROp::FMov, IROp::Mov> },
	{ { IROp::Or, IROp::ShrImm, IROp::Or }, 3, &ThreadedFused<IROp::Or, IROp::ShrImm, IROp::Or> },
	{ { IROp::NWG_Store32_Mov, IROp::NWStore32x2 }, 2, &ThreadedFused<IROp::NWG_Store32_Mov, IROp::NWStore32x2> },
	{ { IROp::StoreVec4, IROp::StoreVec4, IROp::StoreVec4 }, 3, &ThreadedFused<IROp::StoreVec4, IROp::StoreVec4, IROp::StoreVec4> },
	{ { IROp::Store32, IROp::AddConst, IROp::NWStore32x2 }, 3, &ThreadedFused<IROp::Store32, IROp::AddConst, IROp::NWStore32x2> },
	{ { IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32 }, 3, &ThreadedFused<IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32> },
	{ { IROp::FMul, IROp::FCmp }, 2, &ThreadedFused<IROp::FMul, IROp::FCmp> },
	{ { IROp::SarImm, IROp::Mov }, 2, &ThreadedFused<IROp::SarImm, IROp::Mov> },
	{ { IROp::Vec4VfpuMultiDot, IROp::StoreVec4, IROp::StoreVec4, IROp::StoreVec4 }, 4, &ThreadedFused<IROp::Vec4VfpuMultiDot, IROp::StoreVec4, IROp::StoreVec4, IROp::StoreVec4> },
	{ { IROp::SltU, IROp::ExitToConstIfEq }, 2, &ThreadedFused<IROp::SltU, IROp::ExitToConstIfEq> },
	{ { IROp::NWG_Dc_OptAddConst_Store32, IROp::AddConst }, 2, &ThreadedFused<IROp::NWG_Dc_OptAddConst_Store32, IROp::AddConst> },
	{ { IROp::OptAddConst, IROp::NWG_ExitIfNeq_Load32, IROp::NWG_Load32_Load32_Load32_Load32 }, 3, &ThreadedFused<IROp::OptAddConst, IROp::NWG_ExitIfNeq_Load32, IROp::NWG_Load32_Load32_Load32_Load32> },
	{ { IROp::LoadVec4, IROp::Vec4VfpuMultiDot }, 2, &ThreadedFused<IROp::LoadVec4, IROp::Vec4VfpuMultiDot> },
	{ { IROp::NWDcOptAddConst, IROp::SltConst, IROp::OptAddConst, IROp::NWG_ExitIfNeq_Load32 }, 4, &ThreadedFused<IROp::NWDcOptAddConst, IROp::SltConst, IROp::OptAddConst, IROp::NWG_ExitIfNeq_Load32> },
	{ { IROp::NWG_Add_Load32, IROp::Mov }, 2, &ThreadedFused<IROp::NWG_Add_Load32, IROp::Mov> },
	{ { IROp::ShlImm, IROp::OptAndConst }, 2, &ThreadedFused<IROp::ShlImm, IROp::OptAndConst> },
	{ { IROp::LoadVec4, IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot }, 4, &ThreadedFused<IROp::LoadVec4, IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot> },
	{ { IROp::Load8, IROp::NWG_ExitIfNeq_Load32, IROp::ExitToConst }, 3, &ThreadedFused<IROp::Load8, IROp::NWG_ExitIfNeq_Load32, IROp::ExitToConst> },
	{ { IROp::OptAddConst, IROp::SetConst }, 2, &ThreadedFused<IROp::OptAddConst, IROp::SetConst> },
	{ { IROp::Store32, IROp::OptAndConst }, 2, &ThreadedFused<IROp::Store32, IROp::OptAndConst> },
	{ { IROp::Add, IROp::ShlImm }, 2, &ThreadedFused<IROp::Add, IROp::ShlImm> },
	{ { IROp::NWLoad32x3, IROp::OptAddConst, IROp::NWJrRa }, 3, &ThreadedFused<IROp::NWLoad32x3, IROp::OptAddConst, IROp::NWJrRa> },
	{ { IROp::Mov, IROp::ShrImm, IROp::OptAndConst }, 3, &ThreadedFused<IROp::Mov, IROp::ShrImm, IROp::OptAndConst> },
	{ { IROp::Mov, IROp::NWSetConstExitIfNeq }, 2, &ThreadedFused<IROp::Mov, IROp::NWSetConstExitIfNeq> },
	{ { IROp::ExitToConstIfLtZ, IROp::NWDcExitIfNeq }, 2, &ThreadedFused<IROp::ExitToConstIfLtZ, IROp::NWDcExitIfNeq> },
	{ { IROp::NWG_Dc_Load32_Load32, IROp::NWLoad32x3 }, 2, &ThreadedFused<IROp::NWG_Dc_Load32_Load32, IROp::NWLoad32x3> },
	{ { IROp::FCmp, IROp::FpCondToReg, IROp::LoadFloat }, 3, &ThreadedFused<IROp::FCmp, IROp::FpCondToReg, IROp::LoadFloat> },
	{ { IROp::SltConst, IROp::OptAddConst, IROp::NWG_ExitIfNeq_Load32 }, 3, &ThreadedFused<IROp::SltConst, IROp::OptAddConst, IROp::NWG_ExitIfNeq_Load32> },
	{ { IROp::StoreFloat, IROp::LoadFloat, IROp::StoreFloat }, 3, &ThreadedFused<IROp::StoreFloat, IROp::LoadFloat, IROp::StoreFloat> },
	{ { IROp::NWSetConstExitIfEq, IROp::Load32, IROp::AddConst }, 3, &ThreadedFused<IROp::NWSetConstExitIfEq, IROp::Load32, IROp::AddConst> },
	{ { IROp::Store32, IROp::OrConst, IROp::OrConst }, 3, &ThreadedFused<IROp::Store32, IROp::OrConst, IROp::OrConst> },
	{ { IROp::AddConst, IROp::Store32, IROp::AddConst, IROp::NWStore32x2 }, 4, &ThreadedFused<IROp::AddConst, IROp::Store32, IROp::AddConst, IROp::NWStore32x2> },
	{ { IROp::NWStore32x2, IROp::AndConst }, 2, &ThreadedFused<IROp::NWStore32x2, IROp::AndConst> },
	{ { IROp::ShlImm, IROp::ShrImm, IROp::AndConst }, 3, &ThreadedFused<IROp::ShlImm, IROp::ShrImm, IROp::AndConst> },
	{ { IROp::NWG_Dc_OptAddConst_Store32, IROp::Store32 }, 2, &ThreadedFused<IROp::NWG_Dc_OptAddConst_Store32, IROp::Store32> },
	{ { IROp::LoadFloat, IROp::SetConstF }, 2, &ThreadedFused<IROp::LoadFloat, IROp::SetConstF> },
	{ { IROp::NWDcLoad32, IROp::ShlImm }, 2, &ThreadedFused<IROp::NWDcLoad32, IROp::ShlImm> },
	{ { IROp::NWDcOptAddConst, IROp::Mov }, 2, &ThreadedFused<IROp::NWDcOptAddConst, IROp::Mov> },
	{ { IROp::And, IROp::ExitToConstIfNeq }, 2, &ThreadedFused<IROp::And, IROp::ExitToConstIfNeq> },
	{ { IROp::SetConstF, IROp::StoreFloat }, 2, &ThreadedFused<IROp::SetConstF, IROp::StoreFloat> },
	{ { IROp::Slt, IROp::NWDcSetConstx2 }, 2, &ThreadedFused<IROp::Slt, IROp::NWDcSetConstx2> },
	{ { IROp::OptAndConst, IROp::OrConst }, 2, &ThreadedFused<IROp::OptAndConst, IROp::OrConst> },
	{ { IROp::NWG_ExitIfNeq_Load32, IROp::Store32 }, 2, &ThreadedFused<IROp::NWG_ExitIfNeq_Load32, IROp::Store32> },
	{ { IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32x2, IROp::OptAddConst }, 3, &ThreadedFused<IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32x2, IROp::OptAddConst> },
	{ { IROp::StoreFloat, IROp::SetConstF }, 2, &ThreadedFused<IROp::StoreFloat, IROp::SetConstF> },
	{ { IROp::NWDcExitIfEq, IROp::Load16 }, 2, &ThreadedFused<IROp::NWDcExitIfEq, IROp::Load16> },
	{ { IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32AddConst }, 3, &ThreadedFused<IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32AddConst> },
	{ { IROp::FSub, IROp::FMul }, 2, &ThreadedFused<IROp::FSub, IROp::FMul> },
	{ { IROp::NWStore32x3, IROp::Mov }, 2, &ThreadedFused<IROp::NWStore32x3, IROp::Mov> },
	{ { IROp::Vec4VfpuMultiDot, IROp::StoreVec4 }, 2, &ThreadedFused<IROp::Vec4VfpuMultiDot, IROp::StoreVec4> },
	{ { IROp::NWDcLoadFloat, IROp::LoadFloat, IROp::FCmp }, 3, &ThreadedFused<IROp::NWDcLoadFloat, IROp::LoadFloat, IROp::FCmp> },
	{ { IROp::Store8, IROp::Store8, IROp::Store8 }, 3, &ThreadedFused<IROp::Store8, IROp::Store8, IROp::Store8> },
	{ { IROp::SltConst, IROp::ExitToConst }, 2, &ThreadedFused<IROp::SltConst, IROp::ExitToConst> },
	{ { IROp::Load32, IROp::Store32, IROp::AddConst, IROp::Store32 }, 4, &ThreadedFused<IROp::Load32, IROp::Store32, IROp::AddConst, IROp::Store32> },
	{ { IROp::NWDcLoad32, IROp::AddConst, IROp::Store32 }, 3, &ThreadedFused<IROp::NWDcLoad32, IROp::AddConst, IROp::Store32> },
	{ { IROp::AddConst, IROp::NWStore32x2, IROp::Load32 }, 3, &ThreadedFused<IROp::AddConst, IROp::NWStore32x2, IROp::Load32> },
	{ { IROp::LoadVec4, IROp::LoadVec4, IROp::LoadVec4, IROp::Vec4VfpuMultiDot }, 4, &ThreadedFused<IROp::LoadVec4, IROp::LoadVec4, IROp::LoadVec4, IROp::Vec4VfpuMultiDot> },
	{ { IROp::OptAndConst, IROp::NWG_ExitIfNeq_Load32 }, 2, &ThreadedFused<IROp::OptAndConst, IROp::NWG_ExitIfNeq_Load32> },
	{ { IROp::NWLoad32x2, IROp::NWG_OptAddConst_Store32 }, 2, &ThreadedFused<IROp::NWLoad32x2, IROp::NWG_OptAddConst_Store32> },
	{ { IROp::SltUConst, IROp::Load32 }, 2, &ThreadedFused<IROp::SltUConst, IROp::Load32> },
	{ { IROp::NWDcMov, IROp::NWLoad32x2 }, 2, &ThreadedFused<IROp::NWDcMov, IROp::NWLoad32x2> },
	{ { IROp::NWDcLoadFloat, IROp::FCmp, IROp::FpCondToReg, IROp::LoadFloat }, 4, &ThreadedFused<IROp::NWDcLoadFloat, IROp::FCmp, IROp::FpCondToReg, IROp::LoadFloat> },
	{ { IROp::NWLoad32x2, IROp::OptAddConst, IROp::NWJrRa }, 3, &ThreadedFused<IROp::NWLoad32x2, IROp::OptAddConst, IROp::NWJrRa> },
	{ { IROp::ShrImm, IROp::Or, IROp::OptAndConst, IROp::And }, 4, &ThreadedFused<IROp::ShrImm, IROp::Or, IROp::OptAndConst, IROp::And> },
	{ { IROp::ShrImm, IROp::OptAndConst, IROp::OptAndConst, IROp::Or }, 4, &ThreadedFused<IROp::ShrImm, IROp::OptAndConst, IROp::OptAndConst, IROp::Or> },
	{ { IROp::OrConst, IROp::NWSetConstx2, IROp::NWSetConstExitIfEq }, 3, &ThreadedFused<IROp::OrConst, IROp::NWSetConstx2, IROp::NWSetConstExitIfEq> },
	{ { IROp::ShlImm, IROp::Or, IROp::OptAddConst }, 3, &ThreadedFused<IROp::ShlImm, IROp::Or, IROp::OptAddConst> },
	{ { IROp::AddConst, IROp::LoadFloat }, 2, &ThreadedFused<IROp::AddConst, IROp::LoadFloat> },
	{ { IROp::Load32, IROp::Store32, IROp::AddConst }, 3, &ThreadedFused<IROp::Load32, IROp::Store32, IROp::AddConst> },
	{ { IROp::FNeg, IROp::FNeg, IROp::FNeg }, 3, &ThreadedFused<IROp::FNeg, IROp::FNeg, IROp::FNeg> },
	{ { IROp::AndConst, IROp::OrConst, IROp::OrConst }, 3, &ThreadedFused<IROp::AndConst, IROp::OrConst, IROp::OrConst> },
	{ { IROp::ShrImm, IROp::Load32 }, 2, &ThreadedFused<IROp::ShrImm, IROp::Load32> },
	{ { IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32, IROp::NWStore32x3 }, 4, &ThreadedFused<IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32, IROp::NWG_Mov_Store32, IROp::NWStore32x3> },
	{ { IROp::Sub, IROp::SltU, IROp::Sub, IROp::Sub }, 4, &ThreadedFused<IROp::Sub, IROp::SltU, IROp::Sub, IROp::Sub> },
	{ { IROp::ExitToConstIfEq, IROp::NWDcSetConstx2, IROp::ExitToConstIfEq }, 3, &ThreadedFused<IROp::ExitToConstIfEq, IROp::NWDcSetConstx2, IROp::ExitToConstIfEq> },
	{ { IROp::AddConst, IROp::NWStore32x2, IROp::NWDcExitIfEq }, 3, &ThreadedFused<IROp::AddConst, IROp::NWStore32x2, IROp::NWDcExitIfEq> },
	{ { IROp::NWG_ShlImm_Add, IROp::Mov }, 2, &ThreadedFused<IROp::NWG_ShlImm_Add, IROp::Mov> },
	{ { IROp::Store8, IROp::StoreFloat }, 2, &ThreadedFused<IROp::Store8, IROp::StoreFloat> },
	{ { IROp::Store32, IROp::AddConst, IROp::Store32 }, 3, &ThreadedFused<IROp::Store32, IROp::AddConst, IROp::Store32> },
	{ { IROp::Add, IROp::SltConst, IROp::Store32 }, 3, &ThreadedFused<IROp::Add, IROp::SltConst, IROp::Store32> },
	{ { IROp::OrConst, IROp::NWSetConstx2, IROp::NWSetConstExitIfEq, IROp::Load32 }, 4, &ThreadedFused<IROp::OrConst, IROp::NWSetConstx2, IROp::NWSetConstExitIfEq, IROp::Load32> },
	{ { IROp::Store8, IROp::OptAndConst }, 2, &ThreadedFused<IROp::Store8, IROp::OptAndConst> },
	{ { IROp::NWStore32Load32, IROp::ShlImm, IROp::ShlImm, IROp::Sub }, 4, &ThreadedFused<IROp::NWStore32Load32, IROp::ShlImm, IROp::ShlImm, IROp::Sub> },
	{ { IROp::ShrImm, IROp::OptAndConst, IROp::Store32, IROp::OptAndConst }, 4, &ThreadedFused<IROp::ShrImm, IROp::OptAndConst, IROp::Store32, IROp::OptAndConst> },
	{ { IROp::Vec4VfpuMultiDot, IROp::OptAddConst }, 2, &ThreadedFused<IROp::Vec4VfpuMultiDot, IROp::OptAddConst> },
	{ { IROp::Mov, IROp::LoadFloat }, 2, &ThreadedFused<IROp::Mov, IROp::LoadFloat> },
	{ { IROp::LoadFloat, IROp::StoreFloat, IROp::LoadFloat }, 3, &ThreadedFused<IROp::LoadFloat, IROp::StoreFloat, IROp::LoadFloat> },
	{ { IROp::OptAddConst, IROp::Or }, 2, &ThreadedFused<IROp::OptAddConst, IROp::Or> },
	{ { IROp::ExitToConstIfEq, IROp::Load8, IROp::NWDcSetConst, IROp::ExitToConstIfNeq }, 4, &ThreadedFused<IROp::ExitToConstIfEq, IROp::Load8, IROp::NWDcSetConst, IROp::ExitToConstIfNeq> },
	{ { IROp::AndConst, IROp::OrConst, IROp::ShrImm }, 3, &ThreadedFused<IROp::AndConst, IROp::OrConst, IROp::ShrImm> },
	{ { IROp::ShrImm, IROp::ShrImm, IROp::OptAndConst, IROp::OptAndConst }, 4, &ThreadedFused<IROp::ShrImm, IROp::ShrImm, IROp::OptAndConst, IROp::OptAndConst> },
	{ { IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot }, 3, &ThreadedFused<IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot> },
	{ { IROp::OrConst, IROp::OrConst, IROp::OrConst }, 3, &ThreadedFused<IROp::OrConst, IROp::OrConst, IROp::OrConst> },
	{ { IROp::Load16, IROp::ExitToConstIfNeq }, 2, &ThreadedFused<IROp::Load16, IROp::ExitToConstIfNeq> },
	{ { IROp::StoreFloat, IROp::OptFMovToGPRShr8 }, 2, &ThreadedFused<IROp::StoreFloat, IROp::OptFMovToGPRShr8> },
	{ { IROp::NWDcMov, IROp::NWSetConstx2 }, 2, &ThreadedFused<IROp::NWDcMov, IROp::NWSetConstx2> },
	{ { IROp::ExitToConstIfNeq, IROp::Sub, IROp::SltU, IROp::Sub }, 4, &ThreadedFused<IROp::ExitToConstIfNeq, IROp::Sub, IROp::SltU, IROp::Sub> },
	{ { IROp::Or, IROp::ShlImm, IROp::NWMovx2 }, 3, &ThreadedFused<IROp::Or, IROp::ShlImm, IROp::NWMovx2> },
	{ { IROp::Load8, IROp::NWDcSetConst }, 2, &ThreadedFused<IROp::Load8, IROp::NWDcSetConst> },
	{ { IROp::SltConst, IROp::NWSetConstx2 }, 2, &ThreadedFused<IROp::SltConst, IROp::NWSetConstx2> },
	{ { IROp::NWSetConstx2, IROp::ExitToConstIfLeZ }, 2, &ThreadedFused<IROp::NWSetConstx2, IROp::ExitToConstIfLeZ> },
	{ { IROp::NWDcSetConst, IROp::ExitToConstIfNeq, IROp::OptAddConst, IROp::ExitToConst }, 4, &ThreadedFused<IROp::NWDcSetConst, IROp::ExitToConstIfNeq, IROp::OptAddConst, IROp::ExitToConst> },
	{ { IROp::Store32, IROp::NWSetConstx2 }, 2, &ThreadedFused<IROp::Store32, IROp::NWSetConstx2> },
	{ { IROp::Mov, IROp::NWLoad32AddConst }, 2, &ThreadedFused<IROp::Mov, IROp::NWLoad32AddConst> },
	{ { IROp::NWSetConstx2, IROp::NWG_ExitIfNeq_Load32, IROp::Load32 }, 3, &ThreadedFused<IROp::NWSetConstx2, IROp::NWG_ExitIfNeq_Load32, IROp::Load32> },
	{ { IROp::ShrImm, IROp::Mult, IROp::MfLo }, 3, &ThreadedFused<IROp::ShrImm, IROp::Mult, IROp::MfLo> },
	{ { IROp::OptAndConst, IROp::NWG_Store32_Mov }, 2, &ThreadedFused<IROp::OptAndConst, IROp::NWG_Store32_Mov> },
	{ { IROp::SarImm, IROp::ExitToConstIfEq }, 2, &ThreadedFused<IROp::SarImm, IROp::ExitToConstIfEq> },
	{ { IROp::LoadVec4, IROp::FMovToGPR }, 2, &ThreadedFused<IROp::LoadVec4, IROp::FMovToGPR> },
	{ { IROp::NWG_Add_Store32, IROp::Mov }, 2, &ThreadedFused<IROp::NWG_Add_Store32, IROp::Mov> },
	{ { IROp::OptAndConst, IROp::And }, 2, &ThreadedFused<IROp::OptAndConst, IROp::And> },
	{ { IROp::ShrImm, IROp::OptAndConst, IROp::OptAndConst }, 3, &ThreadedFused<IROp::ShrImm, IROp::OptAndConst, IROp::OptAndConst> },
	{ { IROp::NWG_Store32_Mov, IROp::AndConst }, 2, &ThreadedFused<IROp::NWG_Store32_Mov, IROp::AndConst> },
	{ { IROp::NWStore32Load32, IROp::Sub }, 2, &ThreadedFused<IROp::NWStore32Load32, IROp::Sub> },
	{ { IROp::NWSetConstx2, IROp::NWSetConstExitIfEq, IROp::Load32 }, 3, &ThreadedFused<IROp::NWSetConstx2, IROp::NWSetConstExitIfEq, IROp::Load32> },
	{ { IROp::NWG_OptAddConst_Store32, IROp::NWG_OptAddConst_Store32 }, 2, &ThreadedFused<IROp::NWG_OptAddConst_Store32, IROp::NWG_OptAddConst_Store32> },
	{ { IROp::SltUConst, IROp::NWG_Store32_Mov }, 2, &ThreadedFused<IROp::SltUConst, IROp::NWG_Store32_Mov> },
	{ { IROp::StoreFloat, IROp::NWG_Store32_Mov }, 2, &ThreadedFused<IROp::StoreFloat, IROp::NWG_Store32_Mov> },
	{ { IROp::AddConst, IROp::NWDcSetConstx2 }, 2, &ThreadedFused<IROp::AddConst, IROp::NWDcSetConstx2> },
	{ { IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot }, 2, &ThreadedFused<IROp::Vec4VfpuMultiDot, IROp::Vec4VfpuMultiDot> },
	{ { IROp::NWDcOptAddConst, IROp::ShlImm, IROp::ExitToConstIfNeq }, 3, &ThreadedFused<IROp::NWDcOptAddConst, IROp::ShlImm, IROp::ExitToConstIfNeq> },
	{ { IROp::Mov, IROp::ShrImm, IROp::OptAndConst, IROp::Store32 }, 4, &ThreadedFused<IROp::Mov, IROp::ShrImm, IROp::OptAndConst, IROp::Store32> },
	{ { IROp::NWG_ShlImm_Add_Load32, IROp::NWG_Add_Store32 }, 2, &ThreadedFused<IROp::NWG_ShlImm_Add_Load32, IROp::NWG_Add_Store32> },
	{ { IROp::Or, IROp::Store8 }, 2, &ThreadedFused<IROp::Or, IROp::Store8> },
	{ { IROp::NWStore32Load32, IROp::ShrImm, IROp::OptOrConst }, 3, &ThreadedFused<IROp::NWStore32Load32, IROp::ShrImm, IROp::OptOrConst> },
	{ { IROp::Load8, IROp::NWDcSetConst, IROp::ExitToConstIfNeq, IROp::OptAddConst }, 4, &ThreadedFused<IROp::Load8, IROp::NWDcSetConst, IROp::ExitToConstIfNeq, IROp::OptAddConst> },
	{ { IROp::ExitToConstIfEq, IROp::SltU }, 2, &ThreadedFused<IROp::ExitToConstIfEq, IROp::SltU> },
	{ { IROp::NWG_ExitIfEq_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32AddConst }, 4, &ThreadedFused<IROp::NWG_ExitIfEq_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32AddConst> },
	{ { IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32x2, IROp::OptAddConst }, 4, &ThreadedFused<IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWLoad32x2, IROp::OptAddConst> },
	{ { IROp::ShlImm, IROp::OptAddConst, IROp::Load32, IROp::AndConst }, 4, &ThreadedFused<IROp::ShlImm, IROp::OptAddConst, IROp::Load32, IROp::AndConst> },
	{ { IROp::Sub, IROp::Slt }, 2, &ThreadedFused<IROp::Sub, IROp::Slt> },
	{ { IROp::Load32, IROp::NWSetConstx2, IROp::NWG_ExitIfNeq_Load32 }, 3, &ThreadedFused<IROp::Load32, IROp::NWSetConstx2, IROp::NWG_ExitIfNeq_Load32> },
	{ { IROp::Add, IROp::Mult, IROp::MfLo }, 3, &ThreadedFused<IROp::Add, IROp::Mult, IROp::MfLo> },
	{ { IROp::NWStore32Load32, IROp::NWStore32Load32, IROp::NWStore32Load32 }, 3, &ThreadedFused<IROp::NWStore32Load32, IROp::NWStore32Load32, IROp::NWStore32Load32> },
	{ { IROp::MfLo, IROp::Sub }, 2, &ThreadedFused<IROp::MfLo, IROp::Sub> },
	{ { IROp::OptFCvtSWFromGPR, IROp::FCmp }, 2, &ThreadedFused<IROp::OptFCvtSWFromGPR, IROp::FCmp> },
	{ { IROp::NWG_ExitIfNeq_Load32, IROp::Load32, IROp::NWDcExitIfNeq }, 3, &ThreadedFused<IROp::NWG_ExitIfNeq_Load32, IROp::Load32, IROp::NWDcExitIfNeq> },
	{ { IROp::NWG_OptAddConst_Store32, IROp::NWStore32x2, IROp::ExitToConstIfNeq }, 3, &ThreadedFused<IROp::NWG_OptAddConst_Store32, IROp::NWStore32x2, IROp::ExitToConstIfNeq> },
	{ { IROp::Load16Ext, IROp::Store32, IROp::Load16Ext, IROp::Store32 }, 4, &ThreadedFused<IROp::Load16Ext, IROp::Store32, IROp::Load16Ext, IROp::Store32> },
	{ { IROp::NWStore32x2, IROp::Load32, IROp::Store32 }, 3, &ThreadedFused<IROp::NWStore32x2, IROp::Load32, IROp::Store32> },
	{ { IROp::OptAddConst, IROp::NWG_ExitIfNeq_Load32, IROp::NWLoad32x3, IROp::OptAddConst }, 4, &ThreadedFused<IROp::OptAddConst, IROp::NWG_ExitIfNeq_Load32, IROp::NWLoad32x3, IROp::OptAddConst> },
	{ { IROp::Mult, IROp::MfLo, IROp::Add }, 3, &ThreadedFused<IROp::Mult, IROp::MfLo, IROp::Add> },
	{ { IROp::MfLo, IROp::NWLoad32x2 }, 2, &ThreadedFused<IROp::MfLo, IROp::NWLoad32x2> },
	{ { IROp::ShrImm, IROp::NWSetConstExitIfEq }, 2, &ThreadedFused<IROp::ShrImm, IROp::NWSetConstExitIfEq> },
	{ { IROp::FCmp, IROp::FpCondToReg, IROp::SetConst }, 3, &ThreadedFused<IROp::FCmp, IROp::FpCondToReg, IROp::SetConst> },
	{ { IROp::Slt, IROp::Store32, IROp::NWDcExitIfEq }, 3, &ThreadedFused<IROp::Slt, IROp::Store32, IROp::NWDcExitIfEq> },
	{ { IROp::SltConst, IROp::OptAddConst, IROp::NWG_ExitIfNeq_Load32, IROp::NWLoad32x3 }, 4, &ThreadedFused<IROp::SltConst, IROp::OptAddConst, IROp::NWG_ExitIfNeq_Load32, IROp::NWLoad32x3> },
	{ { IROp::NWStoreFloatx2, IROp::StoreFloat, IROp::SetConstF, IROp::StoreFloat }, 4, &ThreadedFused<IROp::NWStoreFloatx2, IROp::StoreFloat, IROp::SetConstF, IROp::StoreFloat> },
	{ { IROp::Sub, IROp::ExitToConstIfGeZ }, 2, &ThreadedFused<IROp::Sub, IROp::ExitToConstIfGeZ> },
	{ { IROp::Store32, IROp::Load16Ext, IROp::NWStore32Load32, IROp::Sub }, 4, &ThreadedFused<IROp::Store32, IROp::Load16Ext, IROp::NWStore32Load32, IROp::Sub> },
	{ { IROp::Sub, IROp::NWG_ShlImm_Add, IROp::ShlImm, IROp::AddConst }, 4, &ThreadedFused<IROp::Sub, IROp::NWG_ShlImm_Add, IROp::ShlImm, IROp::AddConst> },
	{ { IROp::LoadVec4, IROp::FMovToGPR, IROp::FMovToGPR, IROp::FRecip }, 4, &ThreadedFused<IROp::LoadVec4, IROp::FMovToGPR, IROp::FMovToGPR, IROp::FRecip> },
	{ { IROp::Vec4Shuffle, IROp::Vec4Sge }, 2, &ThreadedFused<IROp::Vec4Shuffle, IROp::Vec4Sge> },
	{ { IROp::Vec4Slt, IROp::Vec4Pack31To8, IROp::Vec4Pack31To8, IROp::FMovToGPR }, 4, &ThreadedFused<IROp::Vec4Slt, IROp::Vec4Pack31To8, IROp::Vec4Pack31To8, IROp::FMovToGPR> },
	{ { IROp::Or, IROp::ShrImm, IROp::Or, IROp::OptAndConst }, 4, &ThreadedFused<IROp::Or, IROp::ShrImm, IROp::Or, IROp::OptAndConst> },
	{ { IROp::FNeg, IROp::FNeg, IROp::FNeg, IROp::FNeg }, 4, &ThreadedFused<IROp::FNeg, IROp::FNeg, IROp::FNeg, IROp::FNeg> },
	{ { IROp::Load32, IROp::ShlImm, IROp::Or }, 3, &ThreadedFused<IROp::Load32, IROp::ShlImm, IROp::Or> },
	{ { IROp::ShrImm, IROp::ShlImm, IROp::Or, IROp::ShrImm }, 4, &ThreadedFused<IROp::ShrImm, IROp::ShlImm, IROp::Or, IROp::ShrImm> },
	{ { IROp::Store32, IROp::Load16Ext, IROp::Store32 }, 3, &ThreadedFused<IROp::Store32, IROp::Load16Ext, IROp::Store32> },
	{ { IROp::NWG_Store32_Mov, IROp::AndConst, IROp::SetConst, IROp::ExitToReg }, 4, &ThreadedFused<IROp::NWG_Store32_Mov, IROp::AndConst, IROp::SetConst, IROp::ExitToReg> },
	{ { IROp::FAdd, IROp::AndConst }, 2, &ThreadedFused<IROp::FAdd, IROp::AndConst> },
	{ { IROp::Mov, IROp::Load32, IROp::OptAndConst, IROp::ShrImm }, 4, &ThreadedFused<IROp::Mov, IROp::Load32, IROp::OptAndConst, IROp::ShrImm> },
	{ { IROp::Load16Ext, IROp::Store32, IROp::Load16Ext }, 3, &ThreadedFused<IROp::Load16Ext, IROp::Store32, IROp::Load16Ext> },
	{ { IROp::ShrImm, IROp::ShlImm, IROp::Or }, 3, &ThreadedFused<IROp::ShrImm, IROp::ShlImm, IROp::Or> },
	{ { IROp::Load16Ext, IROp::NWStore32Load32 }, 2, &ThreadedFused<IROp::Load16Ext, IROp::NWStore32Load32> },
	{ { IROp::ShlImm, IROp::Sub, IROp::Add, IROp::AddConst }, 4, &ThreadedFused<IROp::ShlImm, IROp::Sub, IROp::Add, IROp::AddConst> },
	{ { IROp::ShrImm, IROp::AndConst, IROp::Or }, 3, &ThreadedFused<IROp::ShrImm, IROp::AndConst, IROp::Or> },
	{ { IROp::SltU, IROp::SarImm }, 2, &ThreadedFused<IROp::SltU, IROp::SarImm> },
	{ { IROp::FCvtSW, IROp::FCmp }, 2, &ThreadedFused<IROp::FCvtSW, IROp::FCmp> },
	{ { IROp::NWDcMov, IROp::NWMovx2, IROp::Mov }, 3, &ThreadedFused<IROp::NWDcMov, IROp::NWMovx2, IROp::Mov> },
	{ { IROp::NWG_ExitIfNeq_Load32, IROp::NWLoad32x3, IROp::OptAddConst }, 3, &ThreadedFused<IROp::NWG_ExitIfNeq_Load32, IROp::NWLoad32x3, IROp::OptAddConst> },
	{ { IROp::NWStore32Load32, IROp::ShlImm }, 2, &ThreadedFused<IROp::NWStore32Load32, IROp::ShlImm> },
	{ { IROp::MfLo, IROp::NWLoad32x2, IROp::Sub, IROp::Mult }, 4, &ThreadedFused<IROp::MfLo, IROp::NWLoad32x2, IROp::Sub, IROp::Mult> },
	{ { IROp::Load16Ext, IROp::Store32, IROp::Load16Ext, IROp::NWG_ShlImm_Add }, 4, &ThreadedFused<IROp::Load16Ext, IROp::Store32, IROp::Load16Ext, IROp::NWG_ShlImm_Add> },
	{ { IROp::MfLo, IROp::Add, IROp::Mult, IROp::MfLo }, 4, &ThreadedFused<IROp::MfLo, IROp::Add, IROp::Mult, IROp::MfLo> },
	{ { IROp::Add, IROp::Mult, IROp::MfLo, IROp::Sub }, 4, &ThreadedFused<IROp::Add, IROp::Mult, IROp::MfLo, IROp::Sub> },
	{ { IROp::Load16Ext, IROp::NWStore32Load32, IROp::Sub, IROp::Mult }, 4, &ThreadedFused<IROp::Load16Ext, IROp::NWStore32Load32, IROp::Sub, IROp::Mult> },
	{ { IROp::NWLoad32x2, IROp::NWG_Store32_OptAddConst, IROp::NWG_OptAddConst_Store32 }, 3, &ThreadedFused<IROp::NWLoad32x2, IROp::NWG_Store32_OptAddConst, IROp::NWG_OptAddConst_Store32> },
	{ { IROp::Load32, IROp::NWSetConstx2, IROp::NWG_ExitIfNeq_Load32, IROp::Load32 }, 4, &ThreadedFused<IROp::Load32, IROp::NWSetConstx2, IROp::NWG_ExitIfNeq_Load32, IROp::Load32> },
	{ { IROp::NWDcOptAddConst, IROp::NWMovx2, IROp::Store32, IROp::NWSetConstx2 }, 4, &ThreadedFused<IROp::NWDcOptAddConst, IROp::NWMovx2, IROp::Store32, IROp::NWSetConstx2> },
	{ { IROp::AddConst, IROp::NWStore32x2, IROp::Load32, IROp::Store32 }, 4, &ThreadedFused<IROp::AddConst, IROp::NWStore32x2, IROp::Load32, IROp::Store32> },
	{ { IROp::NWDcLoad32, IROp::SltU, IROp::XorConst }, 3, &ThreadedFused<IROp::NWDcLoad32, IROp::SltU, IROp::XorConst> },
	{ { IROp::SltU, IROp::XorConst, IROp::ExitToConstIfEq }, 3, &ThreadedFused<IROp::SltU, IROp::XorConst, IROp::ExitToConstIfEq> },
	{ { IROp::NWG_Store32_OptAddConst, IROp::NWG_Store32_OptAddConst }, 2, &ThreadedFused<IROp::NWG_Store32_OptAddConst, IROp::NWG_Store32_OptAddConst> },
	{ { IROp::NWG_OptAddConst_Store32, IROp::NWStore32x2, IROp::OptAddConst, IROp::ExitToConstIfNeq }, 4, &ThreadedFused<IROp::NWG_OptAddConst_Store32, IROp::NWStore32x2, IROp::OptAddConst, IROp::ExitToConstIfNeq> },
	{ { IROp::NWG_ShlImm_Add_Load32, IROp::NWG_OptAddConst_Store32 }, 2, &ThreadedFused<IROp::NWG_ShlImm_Add_Load32, IROp::NWG_OptAddConst_Store32> },
	{ { IROp::NWG_Dc_OptAddConst_Store32, IROp::Store32, IROp::AddConst, IROp::OptAndConst }, 4, &ThreadedFused<IROp::NWG_Dc_OptAddConst_Store32, IROp::Store32, IROp::AddConst, IROp::OptAndConst> },
	{ { IROp::NWG_ExitIfEq_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32 }, 3, &ThreadedFused<IROp::NWG_ExitIfEq_Load32, IROp::NWG_Load32_Load32_Load32_Load32, IROp::NWG_Load32_Load32_Load32_Load32> },
	{ { IROp::AddConst, IROp::OptAndConst, IROp::NWG_Store32_Mov, IROp::NWG_Mov_Store32 }, 4, &ThreadedFused<IROp::AddConst, IROp::OptAndConst, IROp::NWG_Store32_Mov, IROp::NWG_Mov_Store32> },
#endif
