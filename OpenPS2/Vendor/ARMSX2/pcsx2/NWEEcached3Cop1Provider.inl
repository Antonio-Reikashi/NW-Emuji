// SPDX-License-Identifier: GPL-3.0-or-later
#undef _Fs_
#undef _Ft_
#undef _Fd_
#define _Fs_ fs
#define _Ft_ ft
#define _Fd_ fd
namespace NWEECached3Cop1 {
using namespace R5900::Interpreter::OpcodeImpl::COP1;
void ADD_S(u32 fs, u32 ft, u32 fd) {
#if defined(NW_NOJIT_EE_FPU_CORES) && NW_NOJIT_EE_FPU_CORES
	const EeFpuModel::Result r = EeFpuModel::Interpreter::AddSub( _FsValUl_, _FtValUl_, false );
	_SetFdVal_( r.bits );
	applyResultOU( r );
#else
	const double sum = eeGuardedSum( _FsValUl_, _FtValUl_, false );
	_SetFdVal_( eeRoundToSingle( sum, true ) );
	raiseOrClearOU( sum );
#endif
}
void SUB_S(u32 fs, u32 ft, u32 fd) {
#if defined(NW_NOJIT_EE_FPU_CORES) && NW_NOJIT_EE_FPU_CORES
	const EeFpuModel::Result r = EeFpuModel::Interpreter::AddSub( _FsValUl_, _FtValUl_, true );
	_SetFdVal_( r.bits );
	applyResultOU( r );
#else
	const double sum = eeGuardedSum( _FsValUl_, _FtValUl_, true );
	_SetFdVal_( eeRoundToSingle( sum, true ) );
	raiseOrClearOU( sum );
#endif
}
void MUL_S(u32 fs, u32 ft, u32 fd) {
#if defined(NW_NOJIT_EE_FPU_CORES) && NW_NOJIT_EE_FPU_CORES
	const EeFpuModel::Result r = EeFpuModel::Interpreter::Mul( _FsValUl_, _FtValUl_ );
	_SetFdVal_( r.bits );
	applyResultOU( r );
#else
	const double exact = eeToDouble( _FsValUl_ ) * eeToDouble( _FtValUl_ );
	_SetFdVal_( eeMulRound( _FsValUl_, _FtValUl_, exact ) );
	raiseOrClearOU( exact );
#endif
}
void DIV_S(u32 fs, u32 ft, u32 fd) {
	clearFPUFlags(FPUflagI | FPUflagD);
	u32 saturated;
	if (checkDivideByZero( saturated, _FtValUl_, _FsValUl_, FPUflagD | FPUflagSD, FPUflagI | FPUflagSI))
	{
		_SetFdVal_( saturated );
		return;
	}
	_SetFdVal_( eeDivide( _FsValUl_, _FtValUl_ ) );
}
void SQRT_S(u32 fs, u32 ft, u32 fd) {
	clearFPUFlags(FPUflagI | FPUflagD);
	if ( _FtValUl_ & 0x80000000 )
		_ContVal_ |= FPUflagI | FPUflagSI;
	_SetFdVal_( eeSqrtBits( _FtValUl_ ) );
}
void RSQRT_S(u32 fs, u32 ft, u32 fd) {
	clearFPUFlags(FPUflagD | FPUflagI);
	if ( _FtValUl_ & 0x80000000 )
		_ContVal_ |= FPUflagI | FPUflagSI;
	if ( ( _FtValUl_ & 0x7F800000 ) == 0 ) { 
		_ContVal_ |= ( ( _FsValUl_ & 0x7F800000 ) == 0 ) ? ( FPUflagI | FPUflagSI )
		                                                 : ( FPUflagD | FPUflagSD );
		_SetFdVal_( ( _FsValUl_ & 0x80000000 ) | 0x7FFFFFFF );
		return;
	}
	_SetFdVal_( eeDivide( _FsValUl_, eeSqrtBits( _FtValUl_ ) ) );
}
void MADD_S(u32 fs, u32 ft, u32 fd) {
	const double product = eeToDouble( _FsValUl_ ) * eeToDouble( _FtValUl_ );
	double sum = 0.0;
	_SetFdVal_( eeMulAccumulate( _FsValUl_, _FtValUl_, _FAValUl_, false, &sum ) );
	raiseOrClearOU( product );
	if (madAccumulandOverflowed( product )) return;
	raiseOrClearOU( sum );
}
void MSUB_S(u32 fs, u32 ft, u32 fd) {
	const double product = eeToDouble( _FsValUl_ ) * eeToDouble( _FtValUl_ );
	double sum = 0.0;
	_SetFdVal_( eeMulAccumulate( _FsValUl_, _FtValUl_, _FAValUl_, true, &sum ) );
	raiseOrClearOU( product );
	if (madAccumulandOverflowed( product )) return;
	raiseOrClearOU( sum );
}
void MADDA_S(u32 fs, u32 ft, u32 fd) {
	const double product = eeToDouble( _FsValUl_ ) * eeToDouble( _FtValUl_ );
	double sum = 0.0;
	_SetFAVal_( eeMulAccumulate( _FsValUl_, _FtValUl_, _FAValUl_, false, &sum ) );
	raiseOrClearOU( product );
	if (madAccumulandOverflowed( product )) return;
	raiseOrClearOU( sum );
}
void MSUBA_S(u32 fs, u32 ft, u32 fd) {
	const double product = eeToDouble( _FsValUl_ ) * eeToDouble( _FtValUl_ );
	double sum = 0.0;
	_SetFAVal_( eeMulAccumulate( _FsValUl_, _FtValUl_, _FAValUl_, true, &sum ) );
	raiseOrClearOU( product );
	if (madAccumulandOverflowed( product )) return;
	raiseOrClearOU( sum );
}
void ADDA_S(u32 fs, u32 ft, u32 fd) {
#if defined(NW_NOJIT_EE_FPU_CORES) && NW_NOJIT_EE_FPU_CORES
	const EeFpuModel::Result r = EeFpuModel::Interpreter::AddSub( _FsValUl_, _FtValUl_, false );
	_SetFAVal_( r.bits );
	applyResultOU( r );
#else
	const double sum = eeGuardedSum( _FsValUl_, _FtValUl_, false );
	_SetFAVal_( eeRoundToSingle( sum, true ) );
	raiseOrClearOU( sum );
#endif
}
void SUBA_S(u32 fs, u32 ft, u32 fd) {
#if defined(NW_NOJIT_EE_FPU_CORES) && NW_NOJIT_EE_FPU_CORES
	const EeFpuModel::Result r = EeFpuModel::Interpreter::AddSub( _FsValUl_, _FtValUl_, true );
	_SetFAVal_( r.bits );
	applyResultOU( r );
#else
	const double sum = eeGuardedSum( _FsValUl_, _FtValUl_, true );
	_SetFAVal_( eeRoundToSingle( sum, true ) );
	raiseOrClearOU( sum );
#endif
}
void MULA_S(u32 fs, u32 ft, u32 fd) {
#if defined(NW_NOJIT_EE_FPU_CORES) && NW_NOJIT_EE_FPU_CORES
	const EeFpuModel::Result r = EeFpuModel::Interpreter::Mul( _FsValUl_, _FtValUl_ );
	_SetFAVal_( r.bits );
	applyResultOU( r );
#else
	const double exact = eeToDouble( _FsValUl_ ) * eeToDouble( _FtValUl_ );
	_SetFAVal_( eeMulRound( _FsValUl_, _FtValUl_, exact ) );
	raiseOrClearOU( exact );
#endif
}
void ABS_S(u32 fs, u32 ft, u32 fd) {
	_SetFdVal_( _FsValUl_ & 0x7fffffff );
	clearFPUFlags( FPUflagO | FPUflagU );
}
void NEG_S(u32 fs, u32 ft, u32 fd) {
	_SetFdVal_( _FsValUl_ ^ 0x80000000 );
	clearFPUFlags( FPUflagO | FPUflagU );
}
void MOV_S(u32 fs, u32 ft, u32 fd) {
	_SetFdVal_( _FsValUl_ );
}
void C_F(u32 fs, u32 ft, u32 fd) {
	clearFPUFlags( FPUflagC ); 
}
void C_EQ(u32 fs, u32 ft, u32 fd) {
	C_cond_S(==);
}
void C_LE(u32 fs, u32 ft, u32 fd) {
	C_cond_S(<=);
}
void C_LT(u32 fs, u32 ft, u32 fd) {
	C_cond_S(<);
}
void CVT_S(u32 fs, u32 ft, u32 fd) {
	_SetFdVal_( floatToBits( (float)_FsValSl_ ) );
}
void CVT_W(u32 fs, u32 ft, u32 fd) {
	if ( ( _FsValUl_ & 0x7F800000 ) <= 0x4E800000 ) { _SetFdVal_( (u32)(s32)bitsToFloat( _FsValUl_ ) ); }
	else if ( ( _FsValUl_ & 0x80000000 ) == 0 ) { _SetFdVal_( 0x7fffffff ); }
	else { _SetFdVal_( 0x80000000 ); }
}
void MAX_S(u32 fs, u32 ft, u32 fd) {
	_SetFdVal_( fp_max( _FsValUl_, _FtValUl_ ) );
	clearFPUFlags( FPUflagO | FPUflagU );
}
void MIN_S(u32 fs, u32 ft, u32 fd) {
	_SetFdVal_( fp_min( _FsValUl_, _FtValUl_ ) );
	clearFPUFlags( FPUflagO | FPUflagU );
}
}
#undef _Fs_
#undef _Ft_
#undef _Fd_
#define _Fs_ ((cpuRegs.code >> 11) & 31)
#define _Ft_ ((cpuRegs.code >> 16) & 31)
#define _Fd_ ((cpuRegs.code >> 6) & 31)
