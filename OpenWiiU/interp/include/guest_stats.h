#pragma once
#include <cstdint>

struct PPCInterpreter_t;

void GuestStats_ParseArgs(int argc, char* argv[]);
void GuestStats_PrintSummary(bool exited);
void GuestStats_OnGuestLine(const char* text, int len);
void NWLab_RunSlice(PPCInterpreter_t* hCPU);
void GuestStats_StartMonitor(int intervalSeconds);
