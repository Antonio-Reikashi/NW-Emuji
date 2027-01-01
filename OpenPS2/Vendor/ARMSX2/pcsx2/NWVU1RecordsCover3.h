// SPDX-License-Identifier: GPL-3.0-or-later
#if defined(NW_RC3_V1)
inline bool PairConflict(const Action& a){return a.saveVF||a.saveClip||a.discardLower;}
static void ConflictPair(Context& c,const C::Record* cursor){
    const auto* r=reinterpret_cast<const Record*>(cursor);
    c.vu->cycle=c.base+r->cycleOff;c.vu->VIBackupCycles=Age(c,r->age);
    const auto& a=*static_cast<const Action*>(r->body);
    NWVU1CachedPair::Execute(*c.vu,a,Arithmetic(c));
    [[clang::musttail]] return Next(c,cursor);
}
#else
static void ConflictPair(NW_RF_ARGS){
    Flush(*vu,live,published);
    vu->cycle=c.base+r->cycleOff;vu->VIBackupCycles=Age(c,r->age);
    NWVU1CachedPair::Execute(*vu,*reinterpret_cast<const Action*>(r->aux),Arithmetic(c));
    live=Live(*vu);published=Published(*vu);
    [[clang::musttail]] return Next(NW_RF_PASS);
}
#endif
