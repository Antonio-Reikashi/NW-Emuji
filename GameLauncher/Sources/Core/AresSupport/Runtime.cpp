#if defined(__APPLE__)
#include <CoreFoundation/CFBundle.h>
#endif
#include <ares/ares.hpp>
#include <nall/instruction-set.cpp>
#include <nall/path.cpp>
#include <nall/random.cpp>
#include <ares/debug/debug.cpp>
#include <ares/node/node.cpp>
namespace ares {
Platform* platform=nullptr;
atomic<bool> _runAhead=false;
const string Name="Wayfinder SNES",Version="147",Copyright="ares team, Near et al",
License="ISC",LicenseURI="https://opensource.org/licenses/ISC",Website="ares-emu.net",WebsiteURI="https://ares-emu.net";
const u32 SerializerSignature=0x31545342;
}
