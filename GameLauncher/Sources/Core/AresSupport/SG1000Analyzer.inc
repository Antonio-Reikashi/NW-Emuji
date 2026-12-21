// SPDX-License-Identifier: ISC
// Copyright (c) 2004-2025 ares team, Near et al (ISC, see Ares-LICENSE.txt)
namespace NWClassicAnalyze {
struct SG1000 {
    string location;
    auto analyze(std::vector<u8>& rom) -> string;
};
auto SG1000::analyze(std::vector<u8>& rom) -> string {
  string hash   = Hash::SHA256(rom).digest();
  string board  = "Linear";

  u32 ram = 0;
  n1 expansionRam = 0;

  // BASIC Level II (Japan) (SC-3000) (Program)
  if(hash == "f01ea0e97648915c43a91e2c7116a39f4434b4fc480e764fa2b26cfbf9af32c5") {
    board = "Linear";
    ram = 3_KiB;
    expansionRam = 1;
  }

  // BASIC Level III (Europe, Australia, New Zealand) (SC-3000)
  if(hash == "5e6eed91bf0006fea60c0993d8270150196cd26aa0e5e73eb5a0455560eeb2c4") {
    board = "Linear";
    ram = 32_KiB;
    expansionRam = 1;
  }

  // BASIC Level III (Japan) (SC-3000) (Program)
  if(hash == "7af3c40a976ca2c1e96cdef60e5b2f719a04603289fd08c7079717f8427ea3e8") {
    board = "Linear";
    ram = 32_KiB;
    expansionRam = 1;
  }

  // Bomberman Special (Taiwan) (Chinese Logo) (Unl)
  if (hash == "30417fcd412ad281cd6f72c77ecc107b2c13c719bff2d045dde05ea760c757ff") {
    board = "Taiwan-A";
  }

  // Bomberman Special (Taiwan) (English Logo) (Unl)
  if (hash == "3eff3d6f1f74041f7b732455799d0978ab49724552ff2985f34b76478cd91721") {
    board = "Taiwan-B";
  }

  if(hash == "305ad1ed2aa7b692224b2a0dc5b582ae86e4798cf40c786c1ab73c48eff59b23") {
    board = "Linear";
    ram = 8_KiB;
    expansionRam = 1;
  }

  if (hash =="f071cdc34673e48decf2862f70e443558d916bac5e63553e61d0dda50101342a") {
    board = "Taiwan-B";
  }

  if (hash == "490b01e157172cb06a7234d2675df22fbd3dccad3f7d23db11dd5e73a5659c59") {
    board = "Taiwan-A";
  }

  if (hash == "3106c32c31eb16d9a9534b3975e204a0876c583f48d7a735c325710f03e31f89") {
    board = "Taiwan-A";
  }

  if (hash == "cecc0658956ca46dbc37159a7cd29a12a14b6cb7de91ccea03000cbc5034d0dc") {
    board = "Taiwan-A";
  }

  if (hash == "2f443c61e9e6a55dc609de4c789dde4a9243ec6817d0ff4bfb7b6762cabe4e98") {
    board = "Taiwan-B";
  }

  if(hash == "ae20568a13010c3773928e5073fc25a52006ae0242263c7a31118a4d56fad8da") {
    board = "Linear";
    ram = 2_KiB;
    expansionRam = 1;
  }

  if (hash == "2c01a3383d55b21bda938aaac7889ce6ceeed2ef46452535f30ba9d578cc54e1") {
    board = "Taiwan-A";
  }

  if (hash == "952c8e1788590b1d09c23368e133e76d3db59444787f1afa90be6ab075049734") {
    board = "Taiwan-A";
  }

  if (hash == "f10416a655b2de101ad324695831468de7d9ae5690bdc1106f72c0e78f3fd9fb") {
    board = "Taiwan-B";
  }

  if (hash == "ead9e34e1b4f3f029f99dd0446641056e30a28596b30500bcd5134ac5c968633") {
    board = "Taiwan-A";
  }

  if (hash == "f604b1374673b28e289ecacb85514c6b33a7516b82c8f53c2ec979eada505a60") {
    board = "Taiwan-B";
  }

  if (hash == "dfcc8ac91e6f8004b9cf3d78b3879fcee1f071a97da00578ecd389bf1c954c1d") {
    board = "Taiwan-A";
  }

  if (hash == "1a74c2a02adf19104a319a507d88181337eb5314c558d6696ddcdddf243681e9") {
    board = "Taiwan-A";
  }

  if (hash == "24f25236f743b5aab10dba38b182e52028e99c0093f004406c6973510d2b0875") {
    board = "Taiwan-A";
  }

  if (hash == "eb34e17ed22f0f23a13b39b3c78ecd9fe608d3f9ebd55f025d9812dfbbbf3e2f") {
    board = "Taiwan-A";
  }

  string s;
  s.append("game\n");
  s.append("  name:   ", Medium::name(location), "\n");
  s.append("  title:  ", Medium::name(location), "\n");
  s.append("  sha256: ", hash, "\n");
  s.append("  region: NTSC, PAL\n");
  s.append("  board:  ", board, "\n");
  s.append("    memory\n");
  s.append("      type: ROM\n");
  s.append("      size: 0x", hex(rom.size()), "\n");
  s.append("      content: Program\n");
  if(ram) {
  s.append("    memory\n");
  s.append("      type: RAM\n");
  s.append("      size: 0x", hex(ram), "\n");
  s.append("      content: ", (expansionRam ? "Expansion" : "Save"), "\n");
  }
  return s;
}
}
