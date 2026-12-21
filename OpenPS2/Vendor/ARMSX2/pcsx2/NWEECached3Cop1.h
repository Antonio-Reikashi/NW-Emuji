// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
namespace NWEECached3Cop1 {
void ADD_S(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void SUB_S(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void MUL_S(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void DIV_S(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void SQRT_S(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void RSQRT_S(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void MADD_S(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void MSUB_S(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void MADDA_S(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void MSUBA_S(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void ADDA_S(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void SUBA_S(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void MULA_S(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void ABS_S(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void NEG_S(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void MOV_S(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void C_F(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void C_EQ(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void C_LE(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void C_LT(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void CVT_S(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void CVT_W(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void MAX_S(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
void MIN_S(std::uint32_t fs,std::uint32_t ft,std::uint32_t fd);
}
