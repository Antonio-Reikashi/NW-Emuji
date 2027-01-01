// Copyright (c) 2004-2025 ares team, Near et al (ISC, see Ares-LICENSE.txt)
namespace NWAnalyze {
struct Medium {static auto name(string location)->string{return Location::prefix(location);}};
struct SuperFamicom {
  auto name() -> string { return "Super Famicom"; }
  auto extensions() -> std::vector<string> { return {"sfc", "smc", "swc", "fig"}; }


  auto analyze(std::vector<u8>& rom) -> string;

public:
  string sha256,location;
  auto region() const -> string;
  auto videoRegion() const -> string;
  auto revision() const -> string;
  auto board() const -> string;
  auto label() const -> string;
  auto serial() const -> string;
  auto romSize() const -> u32;
  auto programRomSize() const -> u32;
  auto dataRomSize() const -> u32;
  auto expansionRomSize() const -> u32;
  auto firmwareRomSize() const -> u32;
  auto ramSize() const -> u32;
  auto expansionRamSize() const -> u32;
  auto nonVolatile() const -> bool;

  auto size() const -> u32 { return rom.size(); }
  auto scoreHeader(u32 address) -> u32;
  auto firmwareARM() const -> string;
  auto firmwareEXNEC() const -> string;
  auto firmwareGB() const -> string;
  auto firmwareHITACHI() const -> string;
  auto firmwareNEC() const -> string;

  std::vector<u8> rom; 
  u32 headerAddress = 0;
};

auto SuperFamicom::analyze(std::vector<u8>& rom) -> string {
  if((rom.size() & 0x7fff) == 512) {
    memory::move(&rom[0], &rom[512], rom.size() - 512);
    rom.resize(rom.size() - 512);
  }

  //ignore images too small to be valid
  if(rom.size() < 0x8000) {
    print("[mia] Loading rom failed. Minimum expected rom size is 32768 (0x8000) bytes. Rom size: ", rom.size(), " (0x", hex(rom.size()), ") bytes.\n");
    return {};
  }
  
  u32 LoROM   = scoreHeader(  0x7fb0);
  u32 HiROM   = scoreHeader(  0xffb0);
  u32 ExLoROM = scoreHeader(0x407fb0);
  u32 ExHiROM = scoreHeader(0x40ffb0);
  if(ExLoROM) ExLoROM += 4;
  if(ExHiROM) ExHiROM += 4;

  if(LoROM >= HiROM && LoROM >= ExLoROM && LoROM >= ExHiROM) headerAddress = 0x7fb0;
  else if(HiROM >= ExLoROM && HiROM >= ExHiROM) headerAddress = 0xffb0;
  else if(ExLoROM >= ExHiROM) headerAddress = 0x407fb0;
  else headerAddress = 0x40ffb0;

  string s;
  auto& output = s;
  s.append("game\n");
  s.append("  sha256:   ", sha256, "\n");
  s.append("  name:     ", Medium::name(location), "\n");
  s.append("  title:    ", Medium::name(location), "\n");
  s.append("  label:    ", label(), "\n");
  s.append("  region:   ", region(), "\n");
  s.append("  revision: ", revision(), "\n");
  s.append("  board:    ", board(), "\n");

  auto board = nall::split(this->board().trimRight("#A", 1L), "-");
  if(board.size() <= 1) { board.resize(2); }

  if(auto size = romSize()) {
    if(board[0] == "SPC7110" && size > 0x100000) {
      s.append("    memory\n");
      s.append("      type: ROM\n");
      s.append("      size: 0x100000\n");
      s.append("      content: Program\n");
      s.append("    memory\n");
      s.append("      type: ROM\n");
      s.append("      size: 0x", hex(size - 0x100000), "\n");
      s.append("      content: Data\n");
    } else if(board[0] == "EXSPC7110" && size == 0x700000) {
      s.append("    memory\n");
      s.append("      type: ROM\n");
      s.append("      size: 0x100000\n");
      s.append("      content: Program\n");
      s.append("    memory\n");
      s.append("      type: ROM\n");
      s.append("      size: 0x500000\n");
      s.append("      content: Data\n");
      s.append("    memory\n");
      s.append("      type: ROM\n");
      s.append("      size: 0x100000\n");
      s.append("      content: Expansion\n");
    } else {
      s.append("    memory\n");
      s.append("      type: ROM\n");
      s.append("      size: 0x", hex(size), "\n");
      s.append("      content: Program\n");
    }
  }

  if(auto size = ramSize()) {
    s.append("    memory\n");
    s.append("      type: RAM\n");
    s.append("      size: 0x", hex(size), "\n");
    s.append("      content: Save\n");
  }

  if(auto size = expansionRamSize()) {
    s.append("    memory\n");
    s.append("      type: RAM\n");
    s.append("      size: 0x", hex(size), "\n");
    s.append("      content: Save\n");
  }

  if(board[0] == "ARM") {
    s.append("    memory\n");
    s.append("      type: ROM\n");
    s.append("      size: 0x20000\n");
    s.append("      content: Program\n");
    s.append("      manufacturer: SETA\n");
    s.append("      architecture: ARM6\n");
    s.append("      identifier: ", firmwareARM(), "\n");
    s.append("    memory\n");
    s.append("      type: ROM\n");
    s.append("      size: 0x8000\n");
    s.append("      content: Data\n");
    s.append("      manufacturer: SETA\n");
    s.append("      architecture: ARM6\n");
    s.append("      identifier: ", firmwareARM(), "\n");
    s.append("    memory\n");
    s.append("      type: RAM\n");
    s.append("      size: 0x4000\n");
    s.append("      content: Data\n");
    s.append("      manufacturer: SETA\n");
    s.append("      architecture: ARM6\n");
    s.append("      identifier: ", firmwareARM(), "\n");
    s.append("      volatile\n");
    s.append("    oscillator\n");
    s.append("      frequency: 21440000\n");
  } else if(board[0] == "BS" && board[1] == "MCC") {
    s.append("    memory\n");
    s.append("      type: RAM\n");
    s.append("      size: 0x80000\n");
    s.append("      content: Download\n");
  } else if(board[0] == "EXNEC") {
    s.append("    memory\n");
    s.append("      type: ROM\n");
    s.append("      size: 0xc000\n");
    s.append("      content: Program\n");
    s.append("      manufacturer: NEC\n");
    s.append("      architecture: uPD96050\n");
    s.append("      identifier: ", firmwareEXNEC(), "\n");
    s.append("    memory\n");
    s.append("      type: ROM\n");
    s.append("      size: 0x1000\n");
    s.append("      content: Data\n");
    s.append("      manufacturer: NEC\n");
    s.append("      architecture: uPD96050\n");
    s.append("      identifier: ", firmwareEXNEC(), "\n");
    s.append("    memory\n");
    s.append("      type: RAM\n");
    s.append("      size: 0x1000\n");
    s.append("      content: Data\n");
    s.append("      manufacturer: NEC\n");
    s.append("      architecture: uPD96050\n");
    s.append("      identifier: ", firmwareEXNEC(), "\n");
    s.append("    oscillator\n");
    s.append("      frequency: ", firmwareEXNEC() == "ST010" ? 11000000 : 15000000, "\n");
  } else if(board[0] == "GB") {
    s.append("    memory\n");
    s.append("      type: ROM\n");
    s.append("      size: 0x100\n");
    s.append("      content: Boot\n");
    s.append("      manufacturer: Nintendo\n");
    s.append("      architecture: SM83\n");
    s.append("      identifier: ", firmwareGB(), "\n");
    if(firmwareGB() == "SGB2") {
      s.append("    oscillator\n");
      s.append("      frequency: 20971520\n");
    }
  } else if(board[0] == "GSU") {
  //todo: MARIO CHIP 1 uses CPU oscillator
    s.append("    oscillator\n");
    s.append("      frequency: 21440000\n");
  } else if(board[0] == "HITACHI") {
    s.append("    memory\n");
    s.append("      type: ROM\n");
    s.append("      size: 0xc00\n");
    s.append("      content: Data\n");
    s.append("      manufacturer: Hitachi\n");
    s.append("      architecture: HG51BS169\n");
    s.append("      identifier: ", firmwareHITACHI(), "\n");
    s.append("    memory\n");
    s.append("      type: RAM\n");
    s.append("      size: 0xc00\n");
    s.append("      content: Data\n");
    s.append("      manufacturer: Hitachi\n");
    s.append("      architecture: HG51BS169\n");
    s.append("      identifier: ", firmwareHITACHI(), "\n");
    s.append("      volatile\n");
    s.append("    oscillator\n");
    s.append("      frequency: 20000000\n");
  } else if(board[0] == "NEC") {
    s.append("    memory\n");
    s.append("      type: ROM\n");
    s.append("      size: 0x1800\n");
    s.append("      content: Program\n");
    s.append("      manufacturer: NEC\n");
    s.append("      architecture: uPD7725\n");
    s.append("      identifier: ", firmwareNEC(), "\n");
    s.append("    memory\n");
    s.append("      type: ROM\n");
    s.append("      size: 0x800\n");
    s.append("      content: Data\n");
    s.append("      manufacturer: NEC\n");
    s.append("      architecture: uPD7725\n");
    s.append("      identifier: ", firmwareNEC(), "\n");
    s.append("    memory\n");
    s.append("      type: RAM\n");
    s.append("      size: 0x200\n");
    s.append("      content: Data\n");
    s.append("      manufacturer: NEC\n");
    s.append("      architecture: uPD7725\n");
    s.append("      identifier: ", firmwareNEC(), "\n");
    s.append("      volatile\n");
    s.append("    oscillator\n");
    s.append("      frequency: 7600000\n");
  } else if(board[0] == "SA1" || board[1] == "SA1") {
    s.append("    memory\n");
    s.append("      type: RAM\n");
    s.append("      size: 0x800\n");
    s.append("      content: Internal\n");
    s.append("      volatile\n");
  }

  if(board.back() == "EPSONRTC") {
    s.append("    memory\n");
    s.append("      type: RTC\n");
    s.append("      size: 0x10\n");
    s.append("      content: Time\n");
    s.append("      manufacturer: Epson\n");
  } else if(board.back() == "SHARPRTC") {
    s.append("    memory\n");
    s.append("      type: RTC\n");
    s.append("      size: 0x10\n");
    s.append("      content: Time\n");
    s.append("      manufacturer: Sharp\n");
  }

  return output;
}

auto SuperFamicom::region() const -> string {
  //Unlicensed software (homebrew, ROM hacks, etc) often change the standard region code,
  //and then neglect to change the extended header region code. Thanks to that, we can't
  //decode and display the full game serial + region code.
  return videoRegion();

  string region;

  char A = rom[headerAddress + 0x02];
  char B = rom[headerAddress + 0x03];
  char C = rom[headerAddress + 0x04];
  char D = rom[headerAddress + 0x05];
  auto E = rom[headerAddress + 0x29];

  auto valid = [](char n) { return (n >= '0' && n <= '9') || (n >= 'A' && n <= 'Z'); };
  if(rom[headerAddress + 0x2a] == 0x33 && valid(A) && valid(B) & valid(C) & valid(D)) {
    string code{A, B, C, D};
    if(D == 'B') region = {"SNS-",  code, "-BRA"};
    if(D == 'C') region = {"SNSN-", code, "-ROC"};
    if(D == 'D') region = {"SNSP-", code, "-NOE"};
    if(D == 'E') region = {"SNS-",  code, "-USA"};
    if(D == 'F') region = {"SNSP-", code, "-FRA"};
    if(D == 'H') region = {"SNSP-", code, "-HOL"};
    if(D == 'I') region = {"SNSP-", code, "-ITA"};
    if(D == 'J') region = {"SHVC-", code, "-JPN"};
    if(D == 'K') region = {"SNSN-", code, "-KOR"};
    if(D == 'N') region = {"SNS-",  code, "-CAN"};
    if(D == 'P') region = {"SNSP-", code, "-EUR"};
    if(D == 'S') region = {"SNSP-", code, "-ESP"};
    if(D == 'U') region = {"SNSP-", code, "-AUS"};
    if(D == 'W') region = {"SNSP-", code, "-SCN"};
  }

  if(!region) {
    if(E == 0x00) region = {"JPN"};
    if(E == 0x01) region = {"USA"};
    if(E == 0x02) region = {"EUR"};
    if(E == 0x03) region = {"SCN"};
    if(E == 0x06) region = {"FRA"};
    if(E == 0x07) region = {"HOL"};
    if(E == 0x08) region = {"ESP"};
    if(E == 0x09) region = {"NOE"};
    if(E == 0x0a) region = {"ITA"};
    if(E == 0x0b) region = {"ROC"};
    if(E == 0x0d) region = {"KOR"};
    if(E == 0x0f) region = {"CAN"};
    if(E == 0x10) region = {"BRA"};
    if(E == 0x11) region = {"AUS"};
  }

  return region ? region : "NTSC"_s;
}

auto SuperFamicom::videoRegion() const -> string {
  auto region = rom[headerAddress + 0x29];
  if(region == 0x00) return "NTSC";
  if(region == 0x01) return "NTSC";
  if(region == 0x0b) return "NTSC";
  if(region == 0x0d) return "NTSC";
  if(region == 0x0f) return "NTSC";
  if(region == 0x10) return "NTSC";
  return "PAL";
}

auto SuperFamicom::revision() const -> string {
  string revision;

  char A = rom[headerAddress + 0x02];
  char B = rom[headerAddress + 0x03];
  char C = rom[headerAddress + 0x04];
  char D = rom[headerAddress + 0x05];
  auto E = rom[headerAddress + 0x29];
  auto F = rom[headerAddress + 0x2b];

  auto valid = [](char n) { return (n >= '0' && n <= '9') || (n >= 'A' && n <= 'Z'); };
  if(rom[headerAddress + 0x2a] == 0x33 && valid(A) && valid(B) & valid(C) & valid(D)) {
    string code{A, B, C, D};
    if(D == 'B') revision = {"SNS-",  code, "-", F};
    if(D == 'C') revision = {"SNSN-", code, "-", F};
    if(D == 'D') revision = {"SNSP-", code, "-", F};
    if(D == 'E') revision = {"SNS-",  code, "-", F};
    if(D == 'F') revision = {"SNSP-", code, "-", F};
    if(D == 'H') revision = {"SNSP-", code, "-", F};
    if(D == 'I') revision = {"SNSP-", code, "-", F};
    if(D == 'J') revision = {"SHVC-", code, "-", F};
    if(D == 'K') revision = {"SNSN-", code, "-", F};
    if(D == 'N') revision = {"SNS-",  code, "-", F};
    if(D == 'P') revision = {"SNSP-", code, "-", F};
    if(D == 'S') revision = {"SNSP-", code, "-", F};
    if(D == 'U') revision = {"SNSP-", code, "-", F};
    if(D == 'W') revision = {"SNSP-", code, "-", F};
  }

  if(!revision) {
    revision = {"1.", F};
  }

  return revision ? revision : string{"1.", F};
}

//format: [slot]-[coprocessor]-[mapper]-[ram]-[rtc]
auto SuperFamicom::board() const -> string {
  string board;

  auto mapMode          = rom[headerAddress + 0x25];
  auto cartridgeTypeLo  = rom[headerAddress + 0x26] & 15;
  auto cartridgeTypeHi  = rom[headerAddress + 0x26] >> 4;
  auto cartridgeSubType = rom[headerAddress + 0x0f];

  string mode;
  if(mapMode == 0x20 || mapMode == 0x30) mode = "LOROM-";
  if(mapMode == 0x21 || mapMode == 0x31) mode = "HIROM-";
  if(mapMode == 0x22 || mapMode == 0x32) mode = "SDD1-";
  if(mapMode == 0x23 || mapMode == 0x33) mode = "SA1-";
  if(mapMode == 0x25 || mapMode == 0x35) mode = "EXHIROM-";
  if(mapMode == 0x2a || mapMode == 0x3a) mode = "SPC7110-";

  //many games will store an extra title character, overwriting the map mode
  //further, ExLoROM mode is unofficial, and lacks a mapping mode value
  if(!mode) {
    if(headerAddress ==   0x7fb0) mode = "LOROM-";
    if(headerAddress ==   0xffb0) mode = "HIROM-";
    if(headerAddress == 0x407fb0) mode = "EXLOROM-";
    if(headerAddress == 0x40ffb0) mode = "EXHIROM-";
  }

  //the Sufami Turbo has the non-descriptive label "ADD-ON BASE CASSETE"
  //(yes, missing a T), and its serial "A9PJ" is shared with
  //Bishoujo Senshi Sailor Moon SuperS - Fuwafuwa Panic (Japan)
  //so we identify it with this embedded string
  string sufamiSignature = "BANDAI SFC-ADX";
  auto romSignature = string_view((const char*)rom.data(), sufamiSignature.length());
  if(romSignature == sufamiSignature) board.append("ST-", mode);

  //this game's title overwrite the map mode with '!' (0x21), but is a LOROM game
  if(label() == "YUYU NO QUIZ DE GO!GO") mode = "LOROM-";

  //some ExLoROM titles have mode = LOROM-, let's fix that
  if(mode == "LOROM-" && headerAddress == 0x407fb0) mode = "EXLOROM-";

  bool epsonRTC = false;
  bool sharpRTC = false;

  if(serial() == "ZBSJ") {
  //BS-X: Sore wa Namae o Nusumareta Machi no Monogatari (JPN)
    board.append("BS-MCC-");
  } else if(serial() == "042J") {
    board.append("GB-", mode);
  } else if(serial().match("Z??J")) {
    board.append("BS-", mode);
  } else if(cartridgeTypeLo >= 0x3) {
    if(cartridgeTypeHi == 0x0) board.append("NEC-", mode);
    if(cartridgeTypeHi == 0x1) board.append("GSU-");
    if(cartridgeTypeHi == 0x2) board.append("OBC1-", mode);
    if(cartridgeTypeHi == 0x3) board.append("SA1-");
    if(cartridgeTypeHi == 0x4) board.append("SDD1-");
    if(cartridgeTypeHi == 0x5) board.append(mode), sharpRTC = true;
    if(cartridgeTypeHi == 0xe && cartridgeTypeLo == 0x3) board.append("GB-", mode);
    if(cartridgeTypeHi == 0xf && cartridgeTypeLo == 0x5 && cartridgeSubType == 0x00) board.append("SPC7110-");
    if(cartridgeTypeHi == 0xf && cartridgeTypeLo == 0x9 && cartridgeSubType == 0x00) board.append("SPC7110-"), epsonRTC = true;
    if(cartridgeTypeHi == 0xf                           && cartridgeSubType == 0x01) board.append("EXNEC-", mode);
    if(cartridgeTypeHi == 0xf                           && cartridgeSubType == 0x02) board.append("ARM-", mode);
    if(cartridgeTypeHi == 0xf                           && cartridgeSubType == 0x10) board.append("HITACHI-", mode);
  }
  if(!board) board.append(mode);

  if(ramSize() || expansionRamSize()) board.append("RAM-");
  if(epsonRTC) board.append("EPSONRTC-");
  if(sharpRTC) board.append("SHARPRTC-");

  board.trimRight("-", 1L);

  if(board.beginsWith(    "LOROM-RAM") && romSize() <= 0x200000) board.append("#A");
  if(board.beginsWith("NEC-LOROM-RAM") && romSize() <= 0x100000) board.append("#A");

  if(board.beginsWith("SPC7110-") && romSize() == 0x700000) board.prepend("EX");

  return board;
}

auto SuperFamicom::label() const -> string {
  string label;

  for(u32 n = 0; n < 0x15; n++) {
    auto x = rom[headerAddress + 0x10 + n];
    auto y = n == 0x14 ? 0 : rom[headerAddress + 0x11 + n];

    if(x == 0x00 || x == 0xff);

    else if(x >= 0x20 && x <= 0x7e) label.append((char)x);

    else if(x == 0xa1) label.append("。");
    else if(x == 0xa2) label.append("「");
    else if(x == 0xa3) label.append("」");
    else if(x == 0xa4) label.append("、");
    else if(x == 0xa5) label.append("・");
    else if(x == 0xa6) label.append("ヲ");
    else if(x == 0xa7) label.append("ァ");
    else if(x == 0xa8) label.append("ィ");
    else if(x == 0xa9) label.append("ゥ");
    else if(x == 0xaa) label.append("ェ");
    else if(x == 0xab) label.append("ォ");
    else if(x == 0xac) label.append("ャ");
    else if(x == 0xad) label.append("ュ");
    else if(x == 0xae) label.append("ョ");
    else if(x == 0xaf) label.append("ッ");
    else if(x == 0xb0) label.append("ー");

    else if(x == 0xb1) label.append(                 "ア");
    else if(x == 0xb2) label.append(                 "イ");
    else if(x == 0xb3) label.append(y == 0xde ? "ヴ" : "ウ");
    else if(x == 0xb4) label.append(                 "エ");
    else if(x == 0xb5) label.append(                 "オ");

    else if(x == 0xb6) label.append(y == 0xde ? "ガ" : "カ");
    else if(x == 0xb7) label.append(y == 0xde ? "ギ" : "キ");
    else if(x == 0xb8) label.append(y == 0xde ? "グ" : "ク");
    else if(x == 0xb9) label.append(y == 0xde ? "ゲ" : "ケ");
    else if(x == 0xba) label.append(y == 0xde ? "ゴ" : "コ");

    else if(x == 0xbb) label.append(y == 0xde ? "ザ" : "サ");
    else if(x == 0xbc) label.append(y == 0xde ? "ジ" : "シ");
    else if(x == 0xbd) label.append(y == 0xde ? "ズ" : "ス");
    else if(x == 0xbe) label.append(y == 0xde ? "ゼ" : "セ");
    else if(x == 0xbf) label.append(y == 0xde ? "ゾ" : "ソ");

    else if(x == 0xc0) label.append(y == 0xde ? "ダ" : "タ");
    else if(x == 0xc1) label.append(y == 0xde ? "ヂ" : "チ");
    else if(x == 0xc2) label.append(y == 0xde ? "ヅ" : "ツ");
    else if(x == 0xc3) label.append(y == 0xde ? "デ" : "テ");
    else if(x == 0xc4) label.append(y == 0xde ? "ド" : "ト");

    else if(x == 0xc5) label.append("ナ");
    else if(x == 0xc6) label.append("ニ");
    else if(x == 0xc7) label.append("ヌ");
    else if(x == 0xc8) label.append("ネ");
    else if(x == 0xc9) label.append("ノ");

    else if(x == 0xca) label.append(y == 0xdf ? "パ" : y == 0xde ? "バ" : "ハ");
    else if(x == 0xcb) label.append(y == 0xdf ? "ピ" : y == 0xde ? "ビ" : "ヒ");
    else if(x == 0xcc) label.append(y == 0xdf ? "プ" : y == 0xde ? "ブ" : "フ");
    else if(x == 0xcd) label.append(y == 0xdf ? "ペ" : y == 0xde ? "ベ" : "ヘ");
    else if(x == 0xce) label.append(y == 0xdf ? "ポ" : y == 0xde ? "ボ" : "ホ");

    else if(x == 0xcf) label.append("マ");
    else if(x == 0xd0) label.append("ミ");
    else if(x == 0xd1) label.append("ム");
    else if(x == 0xd2) label.append("メ");
    else if(x == 0xd3) label.append("モ");

    else if(x == 0xd4) label.append("ヤ");
    else if(x == 0xd5) label.append("ユ");
    else if(x == 0xd6) label.append("ヨ");

    else if(x == 0xd7) label.append("ラ");
    else if(x == 0xd8) label.append("リ");
    else if(x == 0xd9) label.append("ル");
    else if(x == 0xda) label.append("レ");
    else if(x == 0xdb) label.append("ロ");

    else if(x == 0xdc) label.append("ワ");
    else if(x == 0xdd) label.append("ン");

    else if(x == 0xde) label.append("\xef\xbe\x9e");
    else if(x == 0xdf) label.append("\xef\xbe\x9f");

    else label.append("?");

    if(y == 0xde && x == 0xb3) n++;
    if(y == 0xde && x >= 0xb6 && x <= 0xc4) n++;
    if(y == 0xde && x >= 0xca && x <= 0xce) n++;
    if(y == 0xdf && x >= 0xca && y <= 0xce) n++;
  }

  return label.strip();
}

auto SuperFamicom::serial() const -> string {
  char A = rom[headerAddress + 0x02];
  char B = rom[headerAddress + 0x03];
  char C = rom[headerAddress + 0x04];
  char D = rom[headerAddress + 0x05];

  auto valid = [](char n) { return (n >= '0' && n <= '9') || (n >= 'A' && n <= 'Z'); };
  if(rom[headerAddress + 0x2a] == 0x33 && valid(A) && valid(B) & valid(C) & valid(D)) {
    return {A, B, C, D};
  }

  return "";
}

auto SuperFamicom::romSize() const -> u32 {
  return size() - firmwareRomSize();
}

auto SuperFamicom::programRomSize() const -> u32 {
  if(board().beginsWith("SPC7110-")) return 0x100000;
  if(board().beginsWith("EXSPC7110-")) return 0x100000;
  return romSize();
}

auto SuperFamicom::dataRomSize() const -> u32 {
  if(board().beginsWith("SPC7110-")) return romSize() - 0x100000;
  if(board().beginsWith("EXSPC7110-")) return 0x500000;
  return 0;
}

auto SuperFamicom::expansionRomSize() const -> u32 {
  if(board().beginsWith("EXSPC7110-")) return 0x100000;
  return 0;
}

//detect if any firmware is appended to the ROM image, and return its size if so
auto SuperFamicom::firmwareRomSize() const -> u32 {
  auto cartridgeTypeLo  = rom[headerAddress + 0x26] & 15;
  auto cartridgeTypeHi  = rom[headerAddress + 0x26] >> 4;
  auto cartridgeSubType = rom[headerAddress + 0x0f];

  if(serial() == "042J" || (cartridgeTypeLo == 0x3 && cartridgeTypeHi == 0xe)) {
    if((size() & 0x7fff) == 0x100) return 0x100;
  }

  if(cartridgeTypeLo >= 0x3 && cartridgeTypeHi == 0xf && cartridgeSubType == 0x10) {
    if((size() & 0x7fff) == 0xc00) return 0xc00;
  }

  if(cartridgeTypeLo >= 0x3 && cartridgeTypeHi == 0x0) {
    if((size() & 0x7fff) == 0x2000) return 0x2000;
  }

  if(cartridgeTypeLo >= 0x3 && cartridgeTypeHi == 0xf && cartridgeSubType == 0x01) {
    if((size() & 0xffff) == 0xd000) return 0xd000;
  }

  if(cartridgeTypeLo >= 0x3 && cartridgeTypeHi == 0xf && cartridgeSubType == 0x02) {
    if((size() & 0x3ffff) == 0x28000) return 0x28000;
  }

  return 0;
}

auto SuperFamicom::ramSize() const -> u32 {
  auto ramSize = rom[headerAddress + 0x28];
  if (ramSize) return (1 << (((ramSize - 1) & 7) + 1)) << 10;
  return 0;
}

auto SuperFamicom::expansionRamSize() const -> u32 {
  if(rom[headerAddress + 0x2a] == 0x33) {
    auto ramSize = rom[headerAddress + 0x0d] & 7;
    if(ramSize) return 1024 << ramSize;
  }
  if((rom[headerAddress + 0x26] >> 4) == 1) {
    //GSU: Starfox / Starwing lacks an extended header; but still has expansion RAM
    return 0x8000;
  }
  return 0;
}

auto SuperFamicom::nonVolatile() const -> bool {
  auto cartridgeTypeLo = rom[headerAddress + 0x26] & 15;
  return cartridgeTypeLo == 0x2 || cartridgeTypeLo == 0x5 || cartridgeTypeLo == 0x6;
}

auto SuperFamicom::scoreHeader(u32 address) -> u32 {
  s32 score = 0;
  if(size() < address + 0x50) return score;

  u8  mapMode     = rom[address + 0x25] & ~0x10;
  u16 complement  = rom[address + 0x2c] << 0 | rom[address + 0x2d] << 8;
  u16 checksum    = rom[address + 0x2e] << 0 | rom[address + 0x2f] << 8;
  u16 resetVector = rom[address + 0x4c] << 0 | rom[address + 0x4d] << 8;
  if(resetVector < 0x8000) return score;

  u8 opcode = rom[(address & ~0x7fff) | (resetVector & 0x7fff)];

  if(opcode == 0x78
  || opcode == 0x18
  || opcode == 0x38
  || opcode == 0x9c
  || opcode == 0x4c
  || opcode == 0x5c
  ) score += 8;

  if(opcode == 0xc2
  || opcode == 0xe2
  || opcode == 0xad
  || opcode == 0xae
  || opcode == 0xac
  || opcode == 0xaf
  || opcode == 0xa9
  || opcode == 0xa2
  || opcode == 0xa0
  || opcode == 0x20
  || opcode == 0x22
  ) score += 4;

  if(opcode == 0x40
  || opcode == 0x60
  || opcode == 0x6b
  || opcode == 0xcd
  || opcode == 0xec
  || opcode == 0xcc
  ) score -= 4;

  if(opcode == 0x00
  || opcode == 0x02
  || opcode == 0xdb
  || opcode == 0x42
  || opcode == 0xff
  ) score -= 8;

  if(checksum + complement == 0xffff) score += 4;

  if(address == 0x7fb0 && mapMode == 0x20) score += 2;
  if(address == 0xffb0 && mapMode == 0x21) score += 2;

  return max(0, score);
}

auto SuperFamicom::firmwareARM() const -> string {
  return "ST018";
}

auto SuperFamicom::firmwareEXNEC() const -> string {
  if(label() == "EXHAUST HEAT2") return "ST010";
  if(label() == "F1 ROC II") return "ST010";
  if(label() == "2DAN MORITA SHOUGI") return "ST011";
  return "ST010";
}

auto SuperFamicom::firmwareGB() const -> string {
  if(label() == "Super GAMEBOY") return "SGB1";
  if(label() == "Super GAMEBOY2") return "SGB2";
  return "SGB1";
}

auto SuperFamicom::firmwareHITACHI() const -> string {
  return "Cx4";
}

auto SuperFamicom::firmwareNEC() const -> string {
  if(label() == "PILOTWINGS") return "DSP1";
  if(label() == "DUNGEON MASTER") return "DSP2";
  if(label() == "SDガンダムGX") return "DSP3";
  if(label() == "PLANETS CHAMP TG3000") return "DSP4";
  if(label() == "TOP GEAR 3000") return "DSP4";
  return "DSP1B";
}

}
