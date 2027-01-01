
#if defined(NW_FUSED_GEN_ENUM)
	NWG_Dc_Load32_Load32,
	NWG_Dc_SetConst_SetConst_Exit,
	NWG_Dc_SetConst_ExitIfEq,
	NWG_Dc_SetConst_Exit,
	NWG_Dc_OptAddConst_Store32,
	NWG_SetConst_SetConst_Exit,
	NWG_SetConst_SetConst_ExitIfEq,
	NWG_Load32_Load32_Load32_Load32,
	NWG_FMov_FMov_FMov_FMov,
	NWG_FMov_FMov,
	NWG_LoadFloat_LoadFloat_LoadFloat,
	NWG_Load32_Exit,
	NWG_ExitIfEq_Load32,
	NWG_ExitIfNeq_Load32,
	NWG_ExitIfEq_Mov,
	NWG_ExitIfNeq_Mov_Exit,
	NWG_Store32_Mov,
	NWG_Store32_OptAddConst,
	NWG_Mov_Exit,
	NWG_Mov_Store32,
	NWG_OptAddConst_Store32,
	NWG_OptAddConst_AndConst_ExitToReg,
	NWG_ShlImm_Add_LoadFloat,
	NWG_ShlImm_Add_Load32,
	NWG_ShlImm_Add,
	NWG_Add_Load32,
	NWG_Add_LoadFloat,
	NWG_Add_Store32,
	NWG_AddConst_Load32,
#if defined(NW_PSP_IR_CMPBRANCH)
	NWG_Load32_SltU_XorConst_ExitIfEq,
	NWG_SltU_XorConst_ExitIfEq,
	NWG_Load32_SltU_ExitIfNeq,
	NWG_Slt_ExitIfEq,
	NWG_Slt_ExitIfNeq,
	NWG_SltU_ExitIfEq,
	NWG_SltU_ExitIfNeq,
	NWG_SltConst_ExitIfEq,
	NWG_SltConst_ExitIfNeq,
	NWG_SltUConst_ExitIfEq,
	NWG_SltUConst_ExitIfNeq,
	NWG_FCmp_FpCondToReg,
#endif
#endif

#if defined(NW_FUSED_GEN_META)
	{ IROp::NWG_Dc_Load32_Load32, "NW:Dc+Load32+Load32", "" },
	{ IROp::NWG_Dc_SetConst_SetConst_Exit, "NW:Dc+SetConst+SetConst+Exit", "" },
	{ IROp::NWG_Dc_SetConst_ExitIfEq, "NW:Dc+SetConst+ExitIfEq", "" },
	{ IROp::NWG_Dc_SetConst_Exit, "NW:Dc+SetConst+Exit", "" },
	{ IROp::NWG_Dc_OptAddConst_Store32, "NW:Dc+OptAddConst+Store32", "" },
	{ IROp::NWG_SetConst_SetConst_Exit, "NW:SetConst+SetConst+Exit", "" },
	{ IROp::NWG_SetConst_SetConst_ExitIfEq, "NW:SetConst+SetConst+ExitIfEq", "" },
	{ IROp::NWG_Load32_Load32_Load32_Load32, "NW:Load32+Load32+Load32+Load32", "" },
	{ IROp::NWG_FMov_FMov_FMov_FMov, "NW:FMov+FMov+FMov+FMov", "" },
	{ IROp::NWG_FMov_FMov, "NW:FMov+FMov", "" },
	{ IROp::NWG_LoadFloat_LoadFloat_LoadFloat, "NW:LoadFloat+LoadFloat+LoadFloat", "" },
	{ IROp::NWG_Load32_Exit, "NW:Load32+Exit", "" },
	{ IROp::NWG_ExitIfEq_Load32, "NW:ExitIfEq+Load32", "" },
	{ IROp::NWG_ExitIfNeq_Load32, "NW:ExitIfNeq+Load32", "" },
	{ IROp::NWG_ExitIfEq_Mov, "NW:ExitIfEq+Mov", "" },
	{ IROp::NWG_ExitIfNeq_Mov_Exit, "NW:ExitIfNeq+Mov+Exit", "" },
	{ IROp::NWG_Store32_Mov, "NW:Store32+Mov", "" },
	{ IROp::NWG_Store32_OptAddConst, "NW:Store32+OptAddConst", "" },
	{ IROp::NWG_Mov_Exit, "NW:Mov+Exit", "" },
	{ IROp::NWG_Mov_Store32, "NW:Mov+Store32", "" },
	{ IROp::NWG_OptAddConst_Store32, "NW:OptAddConst+Store32", "" },
	{ IROp::NWG_OptAddConst_AndConst_ExitToReg, "NW:OptAddConst+AndConst+ExitToReg", "" },
	{ IROp::NWG_ShlImm_Add_LoadFloat, "NW:ShlImm+Add+LoadFloat", "" },
	{ IROp::NWG_ShlImm_Add_Load32, "NW:ShlImm+Add+Load32", "" },
	{ IROp::NWG_ShlImm_Add, "NW:ShlImm+Add", "" },
	{ IROp::NWG_Add_Load32, "NW:Add+Load32", "" },
	{ IROp::NWG_Add_LoadFloat, "NW:Add+LoadFloat", "" },
	{ IROp::NWG_Add_Store32, "NW:Add+Store32", "" },
	{ IROp::NWG_AddConst_Load32, "NW:AddConst+Load32", "" },
#if defined(NW_PSP_IR_CMPBRANCH)
	{ IROp::NWG_Load32_SltU_XorConst_ExitIfEq, "NW:Load32+SltU+XorConst+ExitIfEq", "" },
	{ IROp::NWG_SltU_XorConst_ExitIfEq, "NW:SltU+XorConst+ExitIfEq", "" },
	{ IROp::NWG_Load32_SltU_ExitIfNeq, "NW:Load32+SltU+ExitIfNeq", "" },
	{ IROp::NWG_Slt_ExitIfEq, "NW:Slt+ExitIfEq", "" },
	{ IROp::NWG_Slt_ExitIfNeq, "NW:Slt+ExitIfNeq", "" },
	{ IROp::NWG_SltU_ExitIfEq, "NW:SltU+ExitIfEq", "" },
	{ IROp::NWG_SltU_ExitIfNeq, "NW:SltU+ExitIfNeq", "" },
	{ IROp::NWG_SltConst_ExitIfEq, "NW:SltConst+ExitIfEq", "" },
	{ IROp::NWG_SltConst_ExitIfNeq, "NW:SltConst+ExitIfNeq", "" },
	{ IROp::NWG_SltUConst_ExitIfEq, "NW:SltUConst+ExitIfEq", "" },
	{ IROp::NWG_SltUConst_ExitIfNeq, "NW:SltUConst+ExitIfNeq", "" },
	{ IROp::NWG_FCmp_FpCondToReg, "NW:FCmp+FpCondToReg", "" },
#endif
#endif

#if defined(NW_FUSED_GEN_DISPATCH) && defined(NW_PSP_IR_SUPERINST2)
		dispatch[(int)IROp::NWG_Dc_Load32_Load32] = &&L_NWG_Dc_Load32_Load32;
		dispatch[(int)IROp::NWG_Dc_SetConst_SetConst_Exit] = &&L_NWG_Dc_SetConst_SetConst_Exit;
		dispatch[(int)IROp::NWG_Dc_SetConst_ExitIfEq] = &&L_NWG_Dc_SetConst_ExitIfEq;
		dispatch[(int)IROp::NWG_Dc_SetConst_Exit] = &&L_NWG_Dc_SetConst_Exit;
		dispatch[(int)IROp::NWG_Dc_OptAddConst_Store32] = &&L_NWG_Dc_OptAddConst_Store32;
		dispatch[(int)IROp::NWG_SetConst_SetConst_Exit] = &&L_NWG_SetConst_SetConst_Exit;
		dispatch[(int)IROp::NWG_SetConst_SetConst_ExitIfEq] = &&L_NWG_SetConst_SetConst_ExitIfEq;
		dispatch[(int)IROp::NWG_Load32_Load32_Load32_Load32] = &&L_NWG_Load32_Load32_Load32_Load32;
		dispatch[(int)IROp::NWG_FMov_FMov_FMov_FMov] = &&L_NWG_FMov_FMov_FMov_FMov;
		dispatch[(int)IROp::NWG_FMov_FMov] = &&L_NWG_FMov_FMov;
		dispatch[(int)IROp::NWG_LoadFloat_LoadFloat_LoadFloat] = &&L_NWG_LoadFloat_LoadFloat_LoadFloat;
		dispatch[(int)IROp::NWG_Load32_Exit] = &&L_NWG_Load32_Exit;
		dispatch[(int)IROp::NWG_ExitIfEq_Load32] = &&L_NWG_ExitIfEq_Load32;
		dispatch[(int)IROp::NWG_ExitIfNeq_Load32] = &&L_NWG_ExitIfNeq_Load32;
		dispatch[(int)IROp::NWG_ExitIfEq_Mov] = &&L_NWG_ExitIfEq_Mov;
		dispatch[(int)IROp::NWG_ExitIfNeq_Mov_Exit] = &&L_NWG_ExitIfNeq_Mov_Exit;
		dispatch[(int)IROp::NWG_Store32_Mov] = &&L_NWG_Store32_Mov;
		dispatch[(int)IROp::NWG_Store32_OptAddConst] = &&L_NWG_Store32_OptAddConst;
		dispatch[(int)IROp::NWG_Mov_Exit] = &&L_NWG_Mov_Exit;
		dispatch[(int)IROp::NWG_Mov_Store32] = &&L_NWG_Mov_Store32;
		dispatch[(int)IROp::NWG_OptAddConst_Store32] = &&L_NWG_OptAddConst_Store32;
		dispatch[(int)IROp::NWG_OptAddConst_AndConst_ExitToReg] = &&L_NWG_OptAddConst_AndConst_ExitToReg;
#endif
#if defined(NW_FUSED_GEN_DISPATCH) && defined(NW_PSP_IR_ADDRFOLD)
		dispatch[(int)IROp::NWG_ShlImm_Add_LoadFloat] = &&L_NWG_ShlImm_Add_LoadFloat;
		dispatch[(int)IROp::NWG_ShlImm_Add_Load32] = &&L_NWG_ShlImm_Add_Load32;
		dispatch[(int)IROp::NWG_ShlImm_Add] = &&L_NWG_ShlImm_Add;
		dispatch[(int)IROp::NWG_Add_Load32] = &&L_NWG_Add_Load32;
		dispatch[(int)IROp::NWG_Add_LoadFloat] = &&L_NWG_Add_LoadFloat;
		dispatch[(int)IROp::NWG_Add_Store32] = &&L_NWG_Add_Store32;
		dispatch[(int)IROp::NWG_AddConst_Load32] = &&L_NWG_AddConst_Load32;
#endif
#if defined(NW_FUSED_GEN_DISPATCH) && defined(NW_PSP_IR_CMPBRANCH)
		dispatch[(int)IROp::NWG_Load32_SltU_XorConst_ExitIfEq] = &&L_NWG_Load32_SltU_XorConst_ExitIfEq;
		dispatch[(int)IROp::NWG_SltU_XorConst_ExitIfEq] = &&L_NWG_SltU_XorConst_ExitIfEq;
		dispatch[(int)IROp::NWG_Load32_SltU_ExitIfNeq] = &&L_NWG_Load32_SltU_ExitIfNeq;
		dispatch[(int)IROp::NWG_Slt_ExitIfEq] = &&L_NWG_Slt_ExitIfEq;
		dispatch[(int)IROp::NWG_Slt_ExitIfNeq] = &&L_NWG_Slt_ExitIfNeq;
		dispatch[(int)IROp::NWG_SltU_ExitIfEq] = &&L_NWG_SltU_ExitIfEq;
		dispatch[(int)IROp::NWG_SltU_ExitIfNeq] = &&L_NWG_SltU_ExitIfNeq;
		dispatch[(int)IROp::NWG_SltConst_ExitIfEq] = &&L_NWG_SltConst_ExitIfEq;
		dispatch[(int)IROp::NWG_SltConst_ExitIfNeq] = &&L_NWG_SltConst_ExitIfNeq;
		dispatch[(int)IROp::NWG_SltUConst_ExitIfEq] = &&L_NWG_SltUConst_ExitIfEq;
		dispatch[(int)IROp::NWG_SltUConst_ExitIfNeq] = &&L_NWG_SltUConst_ExitIfNeq;
		dispatch[(int)IROp::NWG_FCmp_FpCondToReg] = &&L_NWG_FCmp_FpCondToReg;
#endif

#if defined(NW_FUSED_GEN_HANDLERS) && defined(NW_PSP_IR_SUPERINST2)
		IR_CASE(NWG_Dc_Load32_Load32)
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
			IR_NEXT;
		}
		IR_CASE(NWG_Dc_SetConst_SetConst_Exit)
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
		IR_CASE(NWG_Dc_SetConst_ExitIfEq)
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
		IR_CASE(NWG_Dc_SetConst_Exit)
		{
			IR_DOWNCOUNT -= (int)inst->constant;
			inst++;
			{
			mips->r[inst->dest] = inst->constant;
			}
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_CASE(NWG_Dc_OptAddConst_Store32)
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
			IR_NEXT;
		}
		IR_CASE(NWG_SetConst_SetConst_Exit)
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
		IR_CASE(NWG_SetConst_SetConst_ExitIfEq)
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
		IR_CASE(NWG_Load32_Load32_Load32_Load32)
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
		IR_CASE(NWG_FMov_FMov_FMov_FMov)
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
		IR_CASE(NWG_FMov_FMov)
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
		IR_CASE(NWG_LoadFloat_LoadFloat_LoadFloat)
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
		IR_CASE(NWG_Load32_Exit)
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_CASE(NWG_ExitIfEq_Load32)
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		IR_CASE(NWG_ExitIfNeq_Load32)
		{
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		IR_CASE(NWG_ExitIfEq_Mov)
		{
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			IR_NEXT;
		}
		IR_CASE(NWG_ExitIfNeq_Mov_Exit)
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
		IR_CASE(NWG_Store32_Mov)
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
		IR_CASE(NWG_Store32_OptAddConst)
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
		IR_CASE(NWG_Mov_Exit)
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1];
			}
			inst++;
			IR_EXIT_CONST(inst->constant);
		}
		IR_CASE(NWG_Mov_Store32)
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
		IR_CASE(NWG_OptAddConst_Store32)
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
		IR_CASE(NWG_OptAddConst_AndConst_ExitToReg)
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
#endif
#if defined(NW_FUSED_GEN_HANDLERS) && defined(NW_PSP_IR_ADDRFOLD)
		IR_CASE(NWG_ShlImm_Add_LoadFloat)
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
		IR_CASE(NWG_ShlImm_Add_Load32)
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
		IR_CASE(NWG_ShlImm_Add)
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
		IR_CASE(NWG_Add_Load32)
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
		IR_CASE(NWG_Add_LoadFloat)
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] + mips->r[inst->src2];
			}
			inst++;
			{
			mips->f[inst->dest] = space.ReadUnchecked_Float(mips->r[inst->src1] + inst->constant);
			}
			IR_NEXT;
		}
		IR_CASE(NWG_Add_Store32)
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
		IR_CASE(NWG_AddConst_Load32)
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
#endif
#if defined(NW_FUSED_GEN_HANDLERS) && defined(NW_PSP_IR_CMPBRANCH)
		IR_CASE(NWG_Load32_SltU_XorConst_ExitIfEq)
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] ^ inst->constant;
			}
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_CASE(NWG_SltU_XorConst_ExitIfEq)
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] ^ inst->constant;
			}
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_CASE(NWG_Load32_SltU_ExitIfNeq)
		{
			{
			mips->r[inst->dest] = space.ReadUnchecked_U32(mips->r[inst->src1] + inst->constant);
			}
			inst++;
			{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			}
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_CASE(NWG_Slt_ExitIfEq)
		{
			{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			}
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_CASE(NWG_Slt_ExitIfNeq)
		{
			{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)mips->r[inst->src2];
			}
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_CASE(NWG_SltU_ExitIfEq)
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			}
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_CASE(NWG_SltU_ExitIfNeq)
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] < mips->r[inst->src2];
			}
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_CASE(NWG_SltConst_ExitIfEq)
		{
			{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			}
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_CASE(NWG_SltConst_ExitIfNeq)
		{
			{
			mips->r[inst->dest] = (s32)mips->r[inst->src1] < (s32)inst->constant;
			}
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_CASE(NWG_SltUConst_ExitIfEq)
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] < inst->constant;
			}
			inst++;
			if (mips->r[inst->src1] == mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_CASE(NWG_SltUConst_ExitIfNeq)
		{
			{
			mips->r[inst->dest] = mips->r[inst->src1] < inst->constant;
			}
			inst++;
			if (mips->r[inst->src1] != mips->r[inst->src2])
				IR_EXIT_CONST(inst->constant);
			IR_NEXT;
		}
		IR_CASE(NWG_FCmp_FpCondToReg)
		{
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
			}
			inst++;
			{
			mips->r[inst->dest] = mips->fpcond;
			}
			IR_NEXT;
		}
#endif

#if defined(NW_FUSED_GEN_PATTERNS)
#if defined(NW_PSP_IR_SUPERINST2)
	{ IROp::NWG_Dc_SetConst_SetConst_Exit, 4, { IROp::Downcount, IROp::SetConst, IROp::SetConst, IROp::ExitToConst } },
	{ IROp::NWG_Load32_Load32_Load32_Load32, 4, { IROp::Load32, IROp::Load32, IROp::Load32, IROp::Load32 } },
	{ IROp::NWG_FMov_FMov_FMov_FMov, 4, { IROp::FMov, IROp::FMov, IROp::FMov, IROp::FMov } },
	{ IROp::NWG_Dc_Load32_Load32, 3, { IROp::Downcount, IROp::Load32, IROp::Load32 } },
	{ IROp::NWG_Dc_SetConst_ExitIfEq, 3, { IROp::Downcount, IROp::SetConst, IROp::ExitToConstIfEq } },
	{ IROp::NWG_Dc_SetConst_Exit, 3, { IROp::Downcount, IROp::SetConst, IROp::ExitToConst } },
	{ IROp::NWG_Dc_OptAddConst_Store32, 3, { IROp::Downcount, IROp::OptAddConst, IROp::Store32 } },
	{ IROp::NWG_SetConst_SetConst_Exit, 3, { IROp::SetConst, IROp::SetConst, IROp::ExitToConst } },
	{ IROp::NWG_SetConst_SetConst_ExitIfEq, 3, { IROp::SetConst, IROp::SetConst, IROp::ExitToConstIfEq } },
	{ IROp::NWG_LoadFloat_LoadFloat_LoadFloat, 3, { IROp::LoadFloat, IROp::LoadFloat, IROp::LoadFloat } },
	{ IROp::NWG_ExitIfNeq_Mov_Exit, 3, { IROp::ExitToConstIfNeq, IROp::Mov, IROp::ExitToConst } },
	{ IROp::NWG_OptAddConst_AndConst_ExitToReg, 3, { IROp::OptAddConst, IROp::AndConst, IROp::ExitToReg } },
	{ IROp::NWG_FMov_FMov, 2, { IROp::FMov, IROp::FMov } },
	{ IROp::NWG_Load32_Exit, 2, { IROp::Load32, IROp::ExitToConst } },
	{ IROp::NWG_ExitIfEq_Load32, 2, { IROp::ExitToConstIfEq, IROp::Load32 } },
	{ IROp::NWG_ExitIfNeq_Load32, 2, { IROp::ExitToConstIfNeq, IROp::Load32 } },
	{ IROp::NWG_ExitIfEq_Mov, 2, { IROp::ExitToConstIfEq, IROp::Mov } },
	{ IROp::NWG_Store32_Mov, 2, { IROp::Store32, IROp::Mov } },
	{ IROp::NWG_Store32_OptAddConst, 2, { IROp::Store32, IROp::OptAddConst } },
	{ IROp::NWG_Mov_Exit, 2, { IROp::Mov, IROp::ExitToConst } },
	{ IROp::NWG_Mov_Store32, 2, { IROp::Mov, IROp::Store32 } },
	{ IROp::NWG_OptAddConst_Store32, 2, { IROp::OptAddConst, IROp::Store32 } },
#endif
#if defined(NW_PSP_IR_ADDRFOLD)
	{ IROp::NWG_ShlImm_Add_LoadFloat, 3, { IROp::ShlImm, IROp::Add, IROp::LoadFloat } },
	{ IROp::NWG_ShlImm_Add_Load32, 3, { IROp::ShlImm, IROp::Add, IROp::Load32 } },
	{ IROp::NWG_ShlImm_Add, 2, { IROp::ShlImm, IROp::Add } },
	{ IROp::NWG_Add_Load32, 2, { IROp::Add, IROp::Load32 } },
	{ IROp::NWG_Add_LoadFloat, 2, { IROp::Add, IROp::LoadFloat } },
	{ IROp::NWG_Add_Store32, 2, { IROp::Add, IROp::Store32 } },
	{ IROp::NWG_AddConst_Load32, 2, { IROp::AddConst, IROp::Load32 } },
#endif
#if defined(NW_PSP_IR_CMPBRANCH)
	{ IROp::NWG_Load32_SltU_XorConst_ExitIfEq, 4, { IROp::Load32, IROp::SltU, IROp::XorConst, IROp::ExitToConstIfEq } },
	{ IROp::NWG_SltU_XorConst_ExitIfEq, 3, { IROp::SltU, IROp::XorConst, IROp::ExitToConstIfEq } },
	{ IROp::NWG_Load32_SltU_ExitIfNeq, 3, { IROp::Load32, IROp::SltU, IROp::ExitToConstIfNeq } },
	{ IROp::NWG_Slt_ExitIfEq, 2, { IROp::Slt, IROp::ExitToConstIfEq } },
	{ IROp::NWG_Slt_ExitIfNeq, 2, { IROp::Slt, IROp::ExitToConstIfNeq } },
	{ IROp::NWG_SltU_ExitIfEq, 2, { IROp::SltU, IROp::ExitToConstIfEq } },
	{ IROp::NWG_SltU_ExitIfNeq, 2, { IROp::SltU, IROp::ExitToConstIfNeq } },
	{ IROp::NWG_SltConst_ExitIfEq, 2, { IROp::SltConst, IROp::ExitToConstIfEq } },
	{ IROp::NWG_SltConst_ExitIfNeq, 2, { IROp::SltConst, IROp::ExitToConstIfNeq } },
	{ IROp::NWG_SltUConst_ExitIfEq, 2, { IROp::SltUConst, IROp::ExitToConstIfEq } },
	{ IROp::NWG_SltUConst_ExitIfNeq, 2, { IROp::SltUConst, IROp::ExitToConstIfNeq } },
	{ IROp::NWG_FCmp_FpCondToReg, 2, { IROp::FCmp, IROp::FpCondToReg } },
#endif
#endif
