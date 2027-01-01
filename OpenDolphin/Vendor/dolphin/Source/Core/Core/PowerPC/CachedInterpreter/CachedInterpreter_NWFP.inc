s32 NWFp_faddsx(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];

  const FPResult sum = NWNI_add(ppc_state, a.PS0AsDouble(), b.PS0AsDouble());

  if (ppc_state.fpscr.VE == 0 || sum.HasNoInvalidExceptions())
  {
    const float result = NWForceSingle(ppc_state.fpscr, sum.value);
    ppc_state.ps[o.d].Fill(result);
    NWFPRFSingle(ppc_state, result);
  }

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_fsubsx(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];

  const FPResult difference = NWNI_sub(ppc_state, a.PS0AsDouble(), b.PS0AsDouble());

  if (ppc_state.fpscr.VE == 0 || difference.HasNoInvalidExceptions())
  {
    const float result = NWForceSingle(ppc_state.fpscr, difference.value);
    ppc_state.ps[o.d].Fill(result);
    NWFPRFSingle(ppc_state, result);
  }

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_fmulsx(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& c = ppc_state.ps[o.c];

  const double c_value = Force25Bit(c.PS0AsDouble());
  const FPResult product = NWNI_mul(ppc_state, a.PS0AsDouble(), c_value);

  if (ppc_state.fpscr.VE == 0 || product.HasNoInvalidExceptions())
  {
    const float result = NWForceSingle(ppc_state.fpscr, product.value);

    ppc_state.ps[o.d].Fill(result);
    NWClearFI(ppc_state);
    NWClearFR(ppc_state);
    NWFPRFSingle(ppc_state, result);
  }

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_fmaddsx(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];
  const auto& c = ppc_state.ps[o.c];

  const FPResult product =
      NWNI_madd<true>(ppc_state, a.PS0AsDouble(), c.PS0AsDouble(), b.PS0AsDouble());

  if (ppc_state.fpscr.VE == 0 || product.HasNoInvalidExceptions())
  {
    const float result = NWForceSingle(ppc_state.fpscr, product.value);

    ppc_state.ps[o.d].Fill(result);
    ppc_state.fpscr.FI = product.value != result;
    NWClearFR(ppc_state);
    NWFPRFSingle(ppc_state, result);
  }

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_fmsubsx(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];
  const auto& c = ppc_state.ps[o.c];

  const FPResult product =
      NWNI_msub<true>(ppc_state, a.PS0AsDouble(), c.PS0AsDouble(), b.PS0AsDouble());

  if (ppc_state.fpscr.VE == 0 || product.HasNoInvalidExceptions())
  {
    const float result = NWForceSingle(ppc_state.fpscr, product.value);
    ppc_state.ps[o.d].Fill(result);
    NWFPRFSingle(ppc_state, result);
  }

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_fnmaddsx(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];
  const auto& c = ppc_state.ps[o.c];

  const FPResult product =
      NWNI_madd<true>(ppc_state, a.PS0AsDouble(), c.PS0AsDouble(), b.PS0AsDouble());

  if (ppc_state.fpscr.VE == 0 || product.HasNoInvalidExceptions())
  {
    const float tmp = NWForceSingle(ppc_state.fpscr, product.value);
    const float result = std::isnan(tmp) ? tmp : -tmp;

    ppc_state.ps[o.d].Fill(result);
    NWFPRFSingle(ppc_state, result);
  }

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_fnmsubsx(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];
  const auto& c = ppc_state.ps[o.c];

  const FPResult product =
      NWNI_msub<true>(ppc_state, a.PS0AsDouble(), c.PS0AsDouble(), b.PS0AsDouble());

  if (ppc_state.fpscr.VE == 0 || product.HasNoInvalidExceptions())
  {
    const float tmp = NWForceSingle(ppc_state.fpscr, product.value);
    const float result = std::isnan(tmp) ? tmp : -tmp;

    ppc_state.ps[o.d].Fill(result);
    NWFPRFSingle(ppc_state, result);
  }

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_faddx(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];

  const FPResult sum = NWNI_add(ppc_state, a.PS0AsDouble(), b.PS0AsDouble());

  if (ppc_state.fpscr.VE == 0 || sum.HasNoInvalidExceptions())
  {
    const double result = NWForceDouble(ppc_state.fpscr, sum.value);
    ppc_state.ps[o.d].SetPS0(result);
    NWFPRFDouble(ppc_state, result);
  }

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_fsubx(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];

  const FPResult difference = NWNI_sub(ppc_state, a.PS0AsDouble(), b.PS0AsDouble());

  if (ppc_state.fpscr.VE == 0 || difference.HasNoInvalidExceptions())
  {
    const double result = NWForceDouble(ppc_state.fpscr, difference.value);
    ppc_state.ps[o.d].SetPS0(result);
    NWFPRFDouble(ppc_state, result);
  }

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_fmulx(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& c = ppc_state.ps[o.c];

  const FPResult product = NWNI_mul(ppc_state, a.PS0AsDouble(), c.PS0AsDouble());

  if (ppc_state.fpscr.VE == 0 || product.HasNoInvalidExceptions())
  {
    const double result = NWForceDouble(ppc_state.fpscr, product.value);

    ppc_state.ps[o.d].SetPS0(result);
    NWClearFI(ppc_state);
    NWClearFR(ppc_state);
    NWFPRFDouble(ppc_state, result);
  }

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_fmaddx(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];
  const auto& c = ppc_state.ps[o.c];

  const FPResult product =
      NWNI_madd<false>(ppc_state, a.PS0AsDouble(), c.PS0AsDouble(), b.PS0AsDouble());

  if (ppc_state.fpscr.VE == 0 || product.HasNoInvalidExceptions())
  {
    const double result = NWForceDouble(ppc_state.fpscr, product.value);
    ppc_state.ps[o.d].SetPS0(result);
    NWFPRFDouble(ppc_state, result);
  }

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_fmsubx(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];
  const auto& c = ppc_state.ps[o.c];

  const FPResult product =
      NWNI_msub<false>(ppc_state, a.PS0AsDouble(), c.PS0AsDouble(), b.PS0AsDouble());

  if (ppc_state.fpscr.VE == 0 || product.HasNoInvalidExceptions())
  {
    const double result = NWForceDouble(ppc_state.fpscr, product.value);
    ppc_state.ps[o.d].SetPS0(result);
    NWFPRFDouble(ppc_state, result);
  }

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_fnmaddx(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];
  const auto& c = ppc_state.ps[o.c];

  const FPResult product =
      NWNI_madd<false>(ppc_state, a.PS0AsDouble(), c.PS0AsDouble(), b.PS0AsDouble());

  if (ppc_state.fpscr.VE == 0 || product.HasNoInvalidExceptions())
  {
    const double tmp = NWForceDouble(ppc_state.fpscr, product.value);
    const double result = std::isnan(tmp) ? tmp : -tmp;

    ppc_state.ps[o.d].SetPS0(result);
    NWFPRFDouble(ppc_state, result);
  }

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_fnmsubx(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];
  const auto& c = ppc_state.ps[o.c];

  const FPResult product =
      NWNI_msub<false>(ppc_state, a.PS0AsDouble(), c.PS0AsDouble(), b.PS0AsDouble());

  if (ppc_state.fpscr.VE == 0 || product.HasNoInvalidExceptions())
  {
    const double tmp = NWForceDouble(ppc_state.fpscr, product.value);
    const double result = std::isnan(tmp) ? tmp : -tmp;

    ppc_state.ps[o.d].SetPS0(result);
    NWFPRFDouble(ppc_state, result);
  }

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_fmrx(PowerPCState& ppc_state, const FpOp& o)
{
  ppc_state.ps[o.d].SetPS0(ppc_state.ps[o.b].PS0AsU64());

  // This is a binary instruction. Does not alter FPSCR
  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_fnegx(PowerPCState& ppc_state, const FpOp& o)
{
  ppc_state.ps[o.d].SetPS0(ppc_state.ps[o.b].PS0AsU64() ^ (UINT64_C(1) << 63));

  // This is a binary instruction. Does not alter FPSCR
  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_fabsx(PowerPCState& ppc_state, const FpOp& o)
{
  ppc_state.ps[o.d].SetPS0(fabs(ppc_state.ps[o.b].PS0AsDouble()));

  // This is a binary instruction. Does not alter FPSCR
  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_frspx(PowerPCState& ppc_state, const FpOp& o)
{
  const double b = ppc_state.ps[o.b].PS0AsDouble();
  const float rounded = NWForceSingle(ppc_state.fpscr, b);

  if (std::isnan(b))
  {
    const bool is_snan = Common::IsSNAN(b);

    if (is_snan)
      NWSetFPException(ppc_state, FPSCR_VXSNAN);

    if (!is_snan || ppc_state.fpscr.VE == 0)
    {
      ppc_state.ps[o.d].Fill(rounded);
      NWFPRFSingle(ppc_state, rounded);
    }

    NWClearFIFR(ppc_state);
  }
  else
  {
    NWSetFI(ppc_state, b != rounded);
    NWSetFR(ppc_state, fabs(rounded) > fabs(b));
    NWFPRFSingle(ppc_state, rounded);
    ppc_state.ps[o.d].Fill(rounded);
  }

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_fresx(PowerPCState& ppc_state, const FpOp& o)
{
  const double b = ppc_state.ps[o.b].PS0AsDouble();

  const auto compute_result = [&ppc_state, &o](double value) {
    const double result = Common::ApproximateReciprocal(value);
    ppc_state.ps[o.d].Fill(result);
    NWFPRFSingle(ppc_state, float(result));
  };

  if (b == 0.0)
  {
    NWSetFPException(ppc_state, FPSCR_ZX);
    NWClearFIFR(ppc_state);

    if (ppc_state.fpscr.ZE == 0)
      compute_result(b);
  }
  else if (Common::IsSNAN(b))
  {
    NWSetFPException(ppc_state, FPSCR_VXSNAN);
    NWClearFIFR(ppc_state);

    if (ppc_state.fpscr.VE == 0)
      compute_result(b);
  }
  else
  {
    if (std::isnan(b) || std::isinf(b))
      NWClearFIFR(ppc_state);

    compute_result(b);
  }

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_frsqrtex(PowerPCState& ppc_state, const FpOp& o)
{
  const double b = ppc_state.ps[o.b].PS0AsDouble();

  const auto compute_result = [&ppc_state, &o](double value) {
    const double result = Common::ApproximateReciprocalSquareRoot(value);
    ppc_state.ps[o.d].SetPS0(result);
    NWFPRFDouble(ppc_state, result);
  };

  if (b < 0.0)
  {
    NWSetFPException(ppc_state, FPSCR_VXSQRT);
    NWClearFIFR(ppc_state);

    if (ppc_state.fpscr.VE == 0)
      compute_result(b);
  }
  else if (b == 0.0)
  {
    NWSetFPException(ppc_state, FPSCR_ZX);
    NWClearFIFR(ppc_state);

    if (ppc_state.fpscr.ZE == 0)
      compute_result(b);
  }
  else if (Common::IsSNAN(b))
  {
    NWSetFPException(ppc_state, FPSCR_VXSNAN);
    NWClearFIFR(ppc_state);

    if (ppc_state.fpscr.VE == 0)
      compute_result(b);
  }
  else
  {
    if (std::isnan(b) || std::isinf(b))
      NWClearFIFR(ppc_state);

    compute_result(b);
  }

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_fdivsx(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];

  const FPResult quotient = NWNI_div(ppc_state, a.PS0AsDouble(), b.PS0AsDouble());
  const bool not_divide_by_zero = ppc_state.fpscr.ZE == 0 || quotient.exception != FPSCR_ZX;
  const bool not_invalid = ppc_state.fpscr.VE == 0 || quotient.HasNoInvalidExceptions();

  if (not_divide_by_zero && not_invalid)
  {
    const float result = NWForceSingle(ppc_state.fpscr, quotient.value);
    ppc_state.ps[o.d].Fill(result);
    NWFPRFSingle(ppc_state, result);
  }

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_fdivx(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];

  const FPResult quotient = NWNI_div(ppc_state, a.PS0AsDouble(), b.PS0AsDouble());
  const bool not_divide_by_zero = ppc_state.fpscr.ZE == 0 || quotient.exception != FPSCR_ZX;
  const bool not_invalid = ppc_state.fpscr.VE == 0 || quotient.HasNoInvalidExceptions();

  if (not_divide_by_zero && not_invalid)
  {
    const double result = NWForceDouble(ppc_state.fpscr, quotient.value);
    ppc_state.ps[o.d].SetPS0(result);
    NWFPRFDouble(ppc_state, result);
  }

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_fselx(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];
  const auto& c = ppc_state.ps[o.c];

  ppc_state.ps[o.d].SetPS0((a.PS0AsDouble() >= -0.0) ? c.PS0AsDouble() : b.PS0AsDouble());

  // This is a binary instruction. Does not alter FPSCR
  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_add(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];

  const float ps0 =
      NWForceSingle(ppc_state.fpscr, NWNI_add(ppc_state, a.PS0AsDouble(), b.PS0AsDouble()).value);
  const float ps1 =
      NWForceSingle(ppc_state.fpscr, NWNI_add(ppc_state, a.PS1AsDouble(), b.PS1AsDouble()).value);

  ppc_state.ps[o.d].SetBoth(ps0, ps1);
  NWFPRFSingle(ppc_state, ps0);

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_sub(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];

  const float ps0 =
      NWForceSingle(ppc_state.fpscr, NWNI_sub(ppc_state, a.PS0AsDouble(), b.PS0AsDouble()).value);
  const float ps1 =
      NWForceSingle(ppc_state.fpscr, NWNI_sub(ppc_state, a.PS1AsDouble(), b.PS1AsDouble()).value);

  ppc_state.ps[o.d].SetBoth(ps0, ps1);
  NWFPRFSingle(ppc_state, ps0);

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_mul(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& c = ppc_state.ps[o.c];

  const double c0 = Force25Bit(c.PS0AsDouble());
  const double c1 = Force25Bit(c.PS1AsDouble());

  const float ps0 = NWForceSingle(ppc_state.fpscr, NWNI_mul(ppc_state, a.PS0AsDouble(), c0).value);
  const float ps1 = NWForceSingle(ppc_state.fpscr, NWNI_mul(ppc_state, a.PS1AsDouble(), c1).value);

  ppc_state.ps[o.d].SetBoth(ps0, ps1);
  NWFPRFSingle(ppc_state, ps0);

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_madd(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];
  const auto& c = ppc_state.ps[o.c];

  const float ps0 = NWForceSingle(
      ppc_state.fpscr,
      NWNI_madd<true>(ppc_state, a.PS0AsDouble(), c.PS0AsDouble(), b.PS0AsDouble()).value);
  const float ps1 = NWForceSingle(
      ppc_state.fpscr,
      NWNI_madd<true>(ppc_state, a.PS1AsDouble(), c.PS1AsDouble(), b.PS1AsDouble()).value);

  ppc_state.ps[o.d].SetBoth(ps0, ps1);
  NWFPRFSingle(ppc_state, ps0);

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_msub(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];
  const auto& c = ppc_state.ps[o.c];

  const float ps0 = NWForceSingle(
      ppc_state.fpscr,
      NWNI_msub<true>(ppc_state, a.PS0AsDouble(), c.PS0AsDouble(), b.PS0AsDouble()).value);
  const float ps1 = NWForceSingle(
      ppc_state.fpscr,
      NWNI_msub<true>(ppc_state, a.PS1AsDouble(), c.PS1AsDouble(), b.PS1AsDouble()).value);

  ppc_state.ps[o.d].SetBoth(ps0, ps1);
  NWFPRFSingle(ppc_state, ps0);

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_nmadd(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];
  const auto& c = ppc_state.ps[o.c];

  const float tmp0 = NWForceSingle(
      ppc_state.fpscr,
      NWNI_madd<true>(ppc_state, a.PS0AsDouble(), c.PS0AsDouble(), b.PS0AsDouble()).value);
  const float tmp1 = NWForceSingle(
      ppc_state.fpscr,
      NWNI_madd<true>(ppc_state, a.PS1AsDouble(), c.PS1AsDouble(), b.PS1AsDouble()).value);

  const float ps0 = std::isnan(tmp0) ? tmp0 : -tmp0;
  const float ps1 = std::isnan(tmp1) ? tmp1 : -tmp1;

  ppc_state.ps[o.d].SetBoth(ps0, ps1);
  NWFPRFSingle(ppc_state, ps0);

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_nmsub(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];
  const auto& c = ppc_state.ps[o.c];

  const float tmp0 = NWForceSingle(
      ppc_state.fpscr,
      NWNI_msub<true>(ppc_state, a.PS0AsDouble(), c.PS0AsDouble(), b.PS0AsDouble()).value);
  const float tmp1 = NWForceSingle(
      ppc_state.fpscr,
      NWNI_msub<true>(ppc_state, a.PS1AsDouble(), c.PS1AsDouble(), b.PS1AsDouble()).value);

  const float ps0 = std::isnan(tmp0) ? tmp0 : -tmp0;
  const float ps1 = std::isnan(tmp1) ? tmp1 : -tmp1;

  ppc_state.ps[o.d].SetBoth(ps0, ps1);
  NWFPRFSingle(ppc_state, ps0);

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_madds0(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];
  const auto& c = ppc_state.ps[o.c];

  const float ps0 = NWForceSingle(
      ppc_state.fpscr,
      NWNI_madd<true>(ppc_state, a.PS0AsDouble(), c.PS0AsDouble(), b.PS0AsDouble()).value);
  const float ps1 = NWForceSingle(
      ppc_state.fpscr,
      NWNI_madd<true>(ppc_state, a.PS1AsDouble(), c.PS0AsDouble(), b.PS1AsDouble()).value);

  ppc_state.ps[o.d].SetBoth(ps0, ps1);
  NWFPRFSingle(ppc_state, ps0);

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_madds1(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];
  const auto& c = ppc_state.ps[o.c];

  const float ps0 = NWForceSingle(
      ppc_state.fpscr,
      NWNI_madd<true>(ppc_state, a.PS0AsDouble(), c.PS1AsDouble(), b.PS0AsDouble()).value);
  const float ps1 = NWForceSingle(
      ppc_state.fpscr,
      NWNI_madd<true>(ppc_state, a.PS1AsDouble(), c.PS1AsDouble(), b.PS1AsDouble()).value);

  ppc_state.ps[o.d].SetBoth(ps0, ps1);
  NWFPRFSingle(ppc_state, ps0);

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_muls0(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& c = ppc_state.ps[o.c];

  const double c0 = Force25Bit(c.PS0AsDouble());
  const float ps0 = NWForceSingle(ppc_state.fpscr, NWNI_mul(ppc_state, a.PS0AsDouble(), c0).value);
  const float ps1 = NWForceSingle(ppc_state.fpscr, NWNI_mul(ppc_state, a.PS1AsDouble(), c0).value);

  ppc_state.ps[o.d].SetBoth(ps0, ps1);
  NWFPRFSingle(ppc_state, ps0);

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_muls1(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& c = ppc_state.ps[o.c];

  const double c1 = Force25Bit(c.PS1AsDouble());
  const float ps0 = NWForceSingle(ppc_state.fpscr, NWNI_mul(ppc_state, a.PS0AsDouble(), c1).value);
  const float ps1 = NWForceSingle(ppc_state.fpscr, NWNI_mul(ppc_state, a.PS1AsDouble(), c1).value);

  ppc_state.ps[o.d].SetBoth(ps0, ps1);
  NWFPRFSingle(ppc_state, ps0);

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_sum0(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];
  const auto& c = ppc_state.ps[o.c];

  const float ps0 =
      NWForceSingle(ppc_state.fpscr, NWNI_add(ppc_state, a.PS0AsDouble(), b.PS1AsDouble()).value);
  const float ps1 = NWForceSingle(ppc_state.fpscr, c.PS1AsDouble());

  ppc_state.ps[o.d].SetBoth(ps0, ps1);
  NWFPRFSingle(ppc_state, ps0);

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_sum1(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];
  const auto& c = ppc_state.ps[o.c];

  const float ps0 = NWForceSingle(ppc_state.fpscr, c.PS0AsDouble());
  const float ps1 =
      NWForceSingle(ppc_state.fpscr, NWNI_add(ppc_state, a.PS0AsDouble(), b.PS1AsDouble()).value);

  ppc_state.ps[o.d].SetBoth(ps0, ps1);
  NWFPRFSingle(ppc_state, ps1);

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_mr(PowerPCState& ppc_state, const FpOp& o)
{
  ppc_state.ps[o.d] = ppc_state.ps[o.b];

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_neg(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& b = ppc_state.ps[o.b];

  ppc_state.ps[o.d].SetBoth(b.PS0AsU64() ^ (UINT64_C(1) << 63),
                                b.PS1AsU64() ^ (UINT64_C(1) << 63));

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_abs(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& b = ppc_state.ps[o.b];

  ppc_state.ps[o.d].SetBoth(b.PS0AsU64() & ~(UINT64_C(1) << 63),
                                b.PS1AsU64() & ~(UINT64_C(1) << 63));

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_nabs(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& b = ppc_state.ps[o.b];

  ppc_state.ps[o.d].SetBoth(b.PS0AsU64() | (UINT64_C(1) << 63),
                                b.PS1AsU64() | (UINT64_C(1) << 63));

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_merge00(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];

  ppc_state.ps[o.d].SetBoth(a.PS0AsDouble(), b.PS0AsDouble());

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_merge01(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];

  ppc_state.ps[o.d].SetBoth(a.PS0AsDouble(), b.PS1AsDouble());

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_merge10(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];

  ppc_state.ps[o.d].SetBoth(a.PS1AsDouble(), b.PS0AsDouble());

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_merge11(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];

  ppc_state.ps[o.d].SetBoth(a.PS1AsDouble(), b.PS1AsDouble());

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_res(PowerPCState& ppc_state, const FpOp& o)
{
  // this code is based on the real hardware tests
  const double a = ppc_state.ps[o.b].PS0AsDouble();
  const double b = ppc_state.ps[o.b].PS1AsDouble();

  if (a == 0.0 || b == 0.0)
  {
    NWSetFPException(ppc_state, FPSCR_ZX);
    NWClearFIFR(ppc_state);
  }

  if (std::isnan(a) || std::isinf(a) || std::isnan(b) || std::isinf(b))
    NWClearFIFR(ppc_state);

  if (Common::IsSNAN(a) || Common::IsSNAN(b))
    NWSetFPException(ppc_state, FPSCR_VXSNAN);

  const double ps0 = Common::ApproximateReciprocal(a);
  const double ps1 = Common::ApproximateReciprocal(b);

  ppc_state.ps[o.d].SetBoth(ps0, ps1);
  NWFPRFSingle(ppc_state, float(ps0));

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_rsqrte(PowerPCState& ppc_state, const FpOp& o)
{
  const double ps0 = ppc_state.ps[o.b].PS0AsDouble();
  const double ps1 = ppc_state.ps[o.b].PS1AsDouble();

  if (ps0 == 0.0 || ps1 == 0.0)
  {
    NWSetFPException(ppc_state, FPSCR_ZX);
    NWClearFIFR(ppc_state);
  }

  if (ps0 < 0.0 || ps1 < 0.0)
  {
    NWSetFPException(ppc_state, FPSCR_VXSQRT);
    NWClearFIFR(ppc_state);
  }

  if (std::isnan(ps0) || std::isinf(ps0) || std::isnan(ps1) || std::isinf(ps1))
    NWClearFIFR(ppc_state);

  if (Common::IsSNAN(ps0) || Common::IsSNAN(ps1))
    NWSetFPException(ppc_state, FPSCR_VXSNAN);

  const float dst_ps0 = NWForceSingle(ppc_state.fpscr, Common::ApproximateReciprocalSquareRoot(ps0));
  const float dst_ps1 = NWForceSingle(ppc_state.fpscr, Common::ApproximateReciprocalSquareRoot(ps1));

  ppc_state.ps[o.d].SetBoth(dst_ps0, dst_ps1);
  NWFPRFSingle(ppc_state, dst_ps0);

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_div(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];

  const float ps0 =
      NWForceSingle(ppc_state.fpscr, NWNI_div(ppc_state, a.PS0AsDouble(), b.PS0AsDouble()).value);
  const float ps1 =
      NWForceSingle(ppc_state.fpscr, NWNI_div(ppc_state, a.PS1AsDouble(), b.PS1AsDouble()).value);

  ppc_state.ps[o.d].SetBoth(ps0, ps1);
  NWFPRFSingle(ppc_state, ps0);

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

s32 NWFp_ps_sel(PowerPCState& ppc_state, const FpOp& o)
{
  const auto& a = ppc_state.ps[o.a];
  const auto& b = ppc_state.ps[o.b];
  const auto& c = ppc_state.ps[o.c];

  ppc_state.ps[o.d].SetBoth(a.PS0AsDouble() >= -0.0 ? c.PS0AsDouble() : b.PS0AsDouble(),
                                a.PS1AsDouble() >= -0.0 ? c.PS1AsDouble() : b.PS1AsDouble());

  if (false)
    ppc_state.UpdateCR1();
  return kSlot + sizeof(o);
}

#define NW_FP_OPS(X) \
  X(faddsx) \
  X(fsubsx) \
  X(fmulsx) \
  X(fmaddsx) \
  X(fmsubsx) \
  X(fnmaddsx) \
  X(fnmsubsx) \
  X(faddx) \
  X(fsubx) \
  X(fmulx) \
  X(fmaddx) \
  X(fmsubx) \
  X(fnmaddx) \
  X(fnmsubx) \
  X(fmrx) \
  X(fnegx) \
  X(fabsx) \
  X(frspx) \
  X(fresx) \
  X(frsqrtex) \
  X(fdivsx) \
  X(fdivx) \
  X(fselx) \
  X(ps_add) \
  X(ps_sub) \
  X(ps_mul) \
  X(ps_madd) \
  X(ps_msub) \
  X(ps_nmadd) \
  X(ps_nmsub) \
  X(ps_madds0) \
  X(ps_madds1) \
  X(ps_muls0) \
  X(ps_muls1) \
  X(ps_sum0) \
  X(ps_sum1) \
  X(ps_mr) \
  X(ps_neg) \
  X(ps_abs) \
  X(ps_nabs) \
  X(ps_merge00) \
  X(ps_merge01) \
  X(ps_merge10) \
  X(ps_merge11) \
  X(ps_res) \
  X(ps_rsqrte) \
  X(ps_div) \
  X(ps_sel)
