#pragma once
#include <cstdint>

struct PPCInterpreter_t;

void LabStats_ParseArgs(int argc, char* argv[]);
void LabStats_PrintSummary(bool exited);
void LabStats_OnGuestLine(const char* text, int len);
void NWLab_RunSlice(PPCInterpreter_t* hCPU);
void LabStats_StartMonitor(int intervalSeconds);
