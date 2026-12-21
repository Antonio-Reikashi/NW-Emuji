// Copyright (c) 2004-2025 ares team, Near et al (ISC, see Ares-LICENSE.txt)
namespace NWClassicAnalyze {
struct WonderSwan { string location,sha256;
  auto name() -> string { return "WonderSwan"; }
  auto extensions() -> std::vector<string> { return {"ws"}; }


  auto analyze(std::vector<u8>& rom) -> string;
  virtual auto mapper(std::vector<u8>& rom) -> string;
};

auto WonderSwan::mapper(std::vector<u8>& rom) -> string {
  return rom[rom.size() - 3] >= 0x01 ? "2003" : "2001";
}

auto WonderSwan::analyze(std::vector<u8>& rom) -> string {
  if(rom.size() < 0x10000) {
    print("[mia] Loading rom failed. Minimum expected rom size is 65536 (0x10000) bytes. Rom size: ", rom.size(), " (0x", hex(rom.size()), ") bytes.\n");
    return {};
  }

  auto hash = Hash::SHA256(rom).digest();

  auto metadata = &rom[rom.size() - 16];

  bool color = metadata[7];

  string ramType;
  u32 ramSize = 0;
  switch(metadata[11]) {
  case 0x01: ramType = "RAM";    ramSize =   32_KiB; break;
  case 0x02: ramType = "RAM";    ramSize =   32_KiB; break;
  case 0x03: ramType = "RAM";    ramSize =  128_KiB; break;
  case 0x04: ramType = "RAM";    ramSize =  256_KiB; break;
  case 0x05: ramType = "RAM";    ramSize =  512_KiB; break;
  case 0x10: ramType = "EEPROM"; ramSize =  128;     break;
  case 0x20: ramType = "EEPROM"; ramSize = 2048;     break;
  case 0x50: ramType = "EEPROM"; ramSize = 1024;     break;
  }

  bool orientation = metadata[12] & 1;
  bool isWideBus = metadata[12] & 4;
  bool hasRTC = metadata[13] == 1;
  bool isWonderWitch = rom.size() == 0x80000
    && rom[0x70000] == 'E'
    && rom[0x70001] == 'L'
    && rom[0x70002] == 'I'
    && rom[0x70003] == 'S'
    && rom[0x70004] == 'A'
    && rom[0x7fff6] == 0x00
    && rom[0x7fff8] == 0x00
    && rom[0x7fffb] == 0x04
    && rom[0x7fffd] == 0x01;

  string s;
  s.append("game\n");
  s.append("  sha256:      ", hash, "\n");
  s.append("  name:        ", Medium::name(location), "\n");
  s.append("  title:       ", Medium::name(location), "\n");
  s.append("  orientation: ", !orientation ? "horizontal" : "vertical", "\n");
  s.append("  board:       ", mapper(rom), "\n");

  s.append("    memory\n");
  if(!isWonderWitch) s.append("      type: ROM\n");
  if(isWonderWitch)  s.append("      type: Flash\n");
  s.append("      size: 0x", hex(rom.size()), "\n");
  if(!isWideBus)     s.append("      width: 8\n");
  if(isWideBus)      s.append("      width: 16\n");
  s.append("      content: Program\n");

  if(ramType && ramSize) {
    s.append("    memory\n");
    s.append("      type: ", ramType, "\n");
    s.append("      size: 0x", hex(ramSize), "\n");
    s.append("      content: Save\n");
  }

  if(hasRTC) {
    s.append("    memory\n");
    s.append("      type: RTC\n");
    s.append("      size: 0x12\n");
    s.append("      content: Time\n");
  }

  return s;
}

}
