// SPDX-License-Identifier: GPL-3.0-or-later
#include <array>
namespace NWVU1DispatchTables {
namespace {
constexpr std::array<Row, 32> kBaseLowerOP_T3_00_OPCODE = {{
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1MI_MOVE,&VU1regsMI_MOVE},{&VU1MI_LQI,&VU1regsMI_LQI},{&VU1MI_DIV,&VU1regsMI_DIV},{&VU1MI_MTIR,&VU1regsMI_MTIR},
    {&VU1MI_RNEXT,&VU1regsMI_RNEXT},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1MI_MFP,&VU1regsMI_MFP},{&VU1MI_XTOP,&VU1regsMI_XTOP},{&VU1MI_XGKICK,&VU1regsMI_XGKICK},
    {&VU1MI_ESADD,&VU1regsMI_ESADD},{&VU1MI_EATANxy,&VU1regsMI_EATANxy},{&VU1MI_ESQRT,&VU1regsMI_ESQRT},{&VU1MI_ESIN,&VU1regsMI_ESIN},
}};
constexpr std::array<Row, 32> kBaseLowerOP_T3_01_OPCODE = {{
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1MI_MR32,&VU1regsMI_MR32},{&VU1MI_SQI,&VU1regsMI_SQI},{&VU1MI_SQRT,&VU1regsMI_SQRT},{&VU1MI_MFIR,&VU1regsMI_MFIR},
    {&VU1MI_RGET,&VU1regsMI_RGET},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1MI_XITOP,&VU1regsMI_XITOP},{&VU1unknown,&VU1regsunknown},
    {&VU1MI_ERSADD,&VU1regsMI_ERSADD},{&VU1MI_EATANxz,&VU1regsMI_EATANxz},{&VU1MI_ERSQRT,&VU1regsMI_ERSQRT},{&VU1MI_EATAN,&VU1regsMI_EATAN},
}};
constexpr std::array<Row, 32> kBaseLowerOP_T3_10_OPCODE = {{
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1MI_LQD,&VU1regsMI_LQD},{&VU1MI_RSQRT,&VU1regsMI_RSQRT},{&VU1MI_ILWR,&VU1regsMI_ILWR},
    {&VU1MI_RINIT,&VU1regsMI_RINIT},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1MI_ELENG,&VU1regsMI_ELENG},{&VU1MI_ESUM,&VU1regsMI_ESUM},{&VU1MI_ERCPR,&VU1regsMI_ERCPR},{&VU1MI_EEXP,&VU1regsMI_EEXP},
}};
constexpr std::array<Row, 32> kBaseLowerOP_T3_11_OPCODE = {{
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1MI_SQD,&VU1regsMI_SQD},{&VU1MI_WAITQ,&VU1regsMI_WAITQ},{&VU1MI_ISWR,&VU1regsMI_ISWR},
    {&VU1MI_RXOR,&VU1regsMI_RXOR},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1MI_ERLENG,&VU1regsMI_ERLENG},{&VU1unknown,&VU1regsunknown},{&VU1MI_WAITP,&VU1regsMI_WAITP},{&VU1unknown,&VU1regsunknown},
}};
constexpr std::array<Row, 64> kBaseLowerOP_OPCODE = {{
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1MI_IADD,&VU1regsMI_IADD},{&VU1MI_ISUB,&VU1regsMI_ISUB},{&VU1MI_IADDI,&VU1regsMI_IADDI},{&VU1unknown,&VU1regsunknown},
    {&VU1MI_IAND,&VU1regsMI_IAND},{&VU1MI_IOR,&VU1regsMI_IOR},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1LowerOP_T3_00,&VU1regsLowerOP_T3_00},{&VU1LowerOP_T3_01,&VU1regsLowerOP_T3_01},{&VU1LowerOP_T3_10,&VU1regsLowerOP_T3_10},{&VU1LowerOP_T3_11,&VU1regsLowerOP_T3_11},
}};
constexpr std::array<Row, 128> kBase_LOWER_OPCODE = {{
    {&VU1MI_LQ,&VU1regsMI_LQ},{&VU1MI_SQ,&VU1regsMI_SQ},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1MI_ILW,&VU1regsMI_ILW},{&VU1MI_ISW,&VU1regsMI_ISW},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1MI_IADDIU,&VU1regsMI_IADDIU},{&VU1MI_ISUBIU,&VU1regsMI_ISUBIU},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1MI_FCEQ,&VU1regsMI_FCEQ},{&VU1MI_FCSET,&VU1regsMI_FCSET},{&VU1MI_FCAND,&VU1regsMI_FCAND},{&VU1MI_FCOR,&VU1regsMI_FCOR},
    {&VU1MI_FSEQ,&VU1regsMI_FSEQ},{&VU1MI_FSSET,&VU1regsMI_FSSET},{&VU1MI_FSAND,&VU1regsMI_FSAND},{&VU1MI_FSOR,&VU1regsMI_FSOR},
    {&VU1MI_FMEQ,&VU1regsMI_FMEQ},{&VU1unknown,&VU1regsunknown},{&VU1MI_FMAND,&VU1regsMI_FMAND},{&VU1MI_FMOR,&VU1regsMI_FMOR},
    {&VU1MI_FCGET,&VU1regsMI_FCGET},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1MI_B,&VU1regsMI_B},{&VU1MI_BAL,&VU1regsMI_BAL},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1MI_JR,&VU1regsMI_JR},{&VU1MI_JALR,&VU1regsMI_JALR},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1MI_IBEQ,&VU1regsMI_IBEQ},{&VU1MI_IBNE,&VU1regsMI_IBNE},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1MI_IBLTZ,&VU1regsMI_IBLTZ},{&VU1MI_IBGTZ,&VU1regsMI_IBGTZ},{&VU1MI_IBLEZ,&VU1regsMI_IBLEZ},{&VU1MI_IBGEZ,&VU1regsMI_IBGEZ},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1LowerOP,&VU1regsLowerOP},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
}};
constexpr std::array<Row, 32> kBase_UPPER_FD_00_TABLE = {{
    {&VU1MI_ADDAx,&VU1regsMI_ADDAx},{&VU1MI_SUBAx,&VU1regsMI_SUBAx},{&VU1MI_MADDAx,&VU1regsMI_MADDAx},{&VU1MI_MSUBAx,&VU1regsMI_MSUBAx},
    {&VU1MI_ITOF0,&VU1regsMI_ITOF0},{&VU1MI_FTOI0,&VU1regsMI_FTOI0},{&VU1MI_MULAx,&VU1regsMI_MULAx},{&VU1MI_MULAq,&VU1regsMI_MULAq},
    {&VU1MI_ADDAq,&VU1regsMI_ADDAq},{&VU1MI_SUBAq,&VU1regsMI_SUBAq},{&VU1MI_ADDA,&VU1regsMI_ADDA},{&VU1MI_SUBA,&VU1regsMI_SUBA},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
}};
constexpr std::array<Row, 32> kBase_UPPER_FD_01_TABLE = {{
    {&VU1MI_ADDAy,&VU1regsMI_ADDAy},{&VU1MI_SUBAy,&VU1regsMI_SUBAy},{&VU1MI_MADDAy,&VU1regsMI_MADDAy},{&VU1MI_MSUBAy,&VU1regsMI_MSUBAy},
    {&VU1MI_ITOF4,&VU1regsMI_ITOF4},{&VU1MI_FTOI4,&VU1regsMI_FTOI4},{&VU1MI_MULAy,&VU1regsMI_MULAy},{&VU1MI_ABS,&VU1regsMI_ABS},
    {&VU1MI_MADDAq,&VU1regsMI_MADDAq},{&VU1MI_MSUBAq,&VU1regsMI_MSUBAq},{&VU1MI_MADDA,&VU1regsMI_MADDA},{&VU1MI_MSUBA,&VU1regsMI_MSUBA},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
}};
constexpr std::array<Row, 32> kBase_UPPER_FD_10_TABLE = {{
    {&VU1MI_ADDAz,&VU1regsMI_ADDAz},{&VU1MI_SUBAz,&VU1regsMI_SUBAz},{&VU1MI_MADDAz,&VU1regsMI_MADDAz},{&VU1MI_MSUBAz,&VU1regsMI_MSUBAz},
    {&VU1MI_ITOF12,&VU1regsMI_ITOF12},{&VU1MI_FTOI12,&VU1regsMI_FTOI12},{&VU1MI_MULAz,&VU1regsMI_MULAz},{&VU1MI_MULAi,&VU1regsMI_MULAi},
    {&VU1MI_ADDAi,&VU1regsMI_ADDAi},{&VU1MI_SUBAi,&VU1regsMI_SUBAi},{&VU1MI_MULA,&VU1regsMI_MULA},{&VU1MI_OPMULA,&VU1regsMI_OPMULA},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
}};
constexpr std::array<Row, 32> kBase_UPPER_FD_11_TABLE = {{
    {&VU1MI_ADDAw,&VU1regsMI_ADDAw},{&VU1MI_SUBAw,&VU1regsMI_SUBAw},{&VU1MI_MADDAw,&VU1regsMI_MADDAw},{&VU1MI_MSUBAw,&VU1regsMI_MSUBAw},
    {&VU1MI_ITOF15,&VU1regsMI_ITOF15},{&VU1MI_FTOI15,&VU1regsMI_FTOI15},{&VU1MI_MULAw,&VU1regsMI_MULAw},{&VU1MI_CLIP,&VU1regsMI_CLIP},
    {&VU1MI_MADDAi,&VU1regsMI_MADDAi},{&VU1MI_MSUBAi,&VU1regsMI_MSUBAi},{&VU1unknown,&VU1regsunknown},{&VU1MI_NOP,&VU1regsMI_NOP},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
}};
constexpr std::array<Row, 64> kBase_UPPER_OPCODE = {{
    {&VU1MI_ADDx,&VU1regsMI_ADDx},{&VU1MI_ADDy,&VU1regsMI_ADDy},{&VU1MI_ADDz,&VU1regsMI_ADDz},{&VU1MI_ADDw,&VU1regsMI_ADDw},
    {&VU1MI_SUBx,&VU1regsMI_SUBx},{&VU1MI_SUBy,&VU1regsMI_SUBy},{&VU1MI_SUBz,&VU1regsMI_SUBz},{&VU1MI_SUBw,&VU1regsMI_SUBw},
    {&VU1MI_MADDx,&VU1regsMI_MADDx},{&VU1MI_MADDy,&VU1regsMI_MADDy},{&VU1MI_MADDz,&VU1regsMI_MADDz},{&VU1MI_MADDw,&VU1regsMI_MADDw},
    {&VU1MI_MSUBx,&VU1regsMI_MSUBx},{&VU1MI_MSUBy,&VU1regsMI_MSUBy},{&VU1MI_MSUBz,&VU1regsMI_MSUBz},{&VU1MI_MSUBw,&VU1regsMI_MSUBw},
    {&VU1MI_MAXx,&VU1regsMI_MAXx},{&VU1MI_MAXy,&VU1regsMI_MAXy},{&VU1MI_MAXz,&VU1regsMI_MAXz},{&VU1MI_MAXw,&VU1regsMI_MAXw},
    {&VU1MI_MINIx,&VU1regsMI_MINIx},{&VU1MI_MINIy,&VU1regsMI_MINIy},{&VU1MI_MINIz,&VU1regsMI_MINIz},{&VU1MI_MINIw,&VU1regsMI_MINIw},
    {&VU1MI_MULx,&VU1regsMI_MULx},{&VU1MI_MULy,&VU1regsMI_MULy},{&VU1MI_MULz,&VU1regsMI_MULz},{&VU1MI_MULw,&VU1regsMI_MULw},
    {&VU1MI_MULq,&VU1regsMI_MULq},{&VU1MI_MAXi,&VU1regsMI_MAXi},{&VU1MI_MULi,&VU1regsMI_MULi},{&VU1MI_MINIi,&VU1regsMI_MINIi},
    {&VU1MI_ADDq,&VU1regsMI_ADDq},{&VU1MI_MADDq,&VU1regsMI_MADDq},{&VU1MI_ADDi,&VU1regsMI_ADDi},{&VU1MI_MADDi,&VU1regsMI_MADDi},
    {&VU1MI_SUBq,&VU1regsMI_SUBq},{&VU1MI_MSUBq,&VU1regsMI_MSUBq},{&VU1MI_SUBi,&VU1regsMI_SUBi},{&VU1MI_MSUBi,&VU1regsMI_MSUBi},
    {&VU1MI_ADD,&VU1regsMI_ADD},{&VU1MI_MADD,&VU1regsMI_MADD},{&VU1MI_MUL,&VU1regsMI_MUL},{&VU1MI_MAX,&VU1regsMI_MAX},
    {&VU1MI_SUB,&VU1regsMI_SUB},{&VU1MI_MSUB,&VU1regsMI_MSUB},{&VU1MI_OPMSUB,&VU1regsMI_OPMSUB},{&VU1MI_MINI,&VU1regsMI_MINI},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},{&VU1unknown,&VU1regsunknown},
    {&VU1_UPPER_FD_00,&VU1regs_UPPER_FD_00},{&VU1_UPPER_FD_01,&VU1regs_UPPER_FD_01},{&VU1_UPPER_FD_10,&VU1regs_UPPER_FD_10},{&VU1_UPPER_FD_11,&VU1regs_UPPER_FD_11},
}};
constexpr std::array<Row, 2048> MakeUpper() {
    std::array<Row, 2048> rows{};
    for (unsigned word=0; word<rows.size(); ++word) {
        const unsigned op=word&63u, fd=(word>>6)&31u;
        switch(op) {
        case 60: rows[word]=kBase_UPPER_FD_00_TABLE[fd]; break;
        case 61: rows[word]=kBase_UPPER_FD_01_TABLE[fd]; break;
        case 62: rows[word]=kBase_UPPER_FD_10_TABLE[fd]; break;
        case 63: rows[word]=kBase_UPPER_FD_11_TABLE[fd]; break;
        default: rows[word]=kBase_UPPER_OPCODE[op]; break;
        }
    }
    return rows;
}
constexpr std::array<Row, 2048> MakeLowerOp() {
    std::array<Row, 2048> rows{};
    for (unsigned word=0; word<rows.size(); ++word) {
        const unsigned op=word&63u, fd=(word>>6)&31u;
        switch(op) {
        case 60: rows[word]=kBaseLowerOP_T3_00_OPCODE[fd]; break;
        case 61: rows[word]=kBaseLowerOP_T3_01_OPCODE[fd]; break;
        case 62: rows[word]=kBaseLowerOP_T3_10_OPCODE[fd]; break;
        case 63: rows[word]=kBaseLowerOP_T3_11_OPCODE[fd]; break;
        default: rows[word]=kBaseLowerOP_OPCODE[op]; break;
        }
    }
    return rows;
}
constinit const std::array<Row,2048> kUpper=MakeUpper();
constinit const std::array<Row,2048> kLowerOp=MakeLowerOp();
constinit const std::array<Row,128> kLowerMain=kBase_LOWER_OPCODE;
static_assert(sizeof(kUpper)+sizeof(kLowerOp)+sizeof(kLowerMain)==67584);
}
Dispatch Resolve(std::uint32_t lower,std::uint32_t upper) {
    const Row u=kUpper[upper&2047u];
    const unsigned op=lower>>25;
    const Row l=(op==64u) ? kLowerOp[lower&2047u] : kLowerMain[op];
    return {u.execute,l.execute,u.registers,l.registers};
}
}
