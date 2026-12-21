// Copyright (c) 2004-2025 ares team, Near et al (ISC, see Ares-LICENSE.txt)
namespace NWClassicAnalyze {
struct MegaDrive { string location,sha256;
  auto name() -> string { return "Mega Drive"; }
  auto extensions() -> std::vector<string> { return {"md", "gen", "bin"}; }


  auto analyze(std::vector<u8>& rom) -> string;
  auto analyzeStorage(std::vector<u8>& rom, string hash) -> void;
  auto analyzePeripherals(std::vector<u8>& rom, string hash) -> void;
  auto analyzeCopyProtection(std::vector<u8>& rom, string hash) -> void;
  auto analyzeRegion(std::vector<u8>& rom, string hash) -> void;

  string board;
  std::vector<string> regions;

  struct RAM {
    explicit operator bool() const { return mode && size != 0; }

    string mode;
    u32 address = 0x200000;
    u32 size = 0;
    bool enable = 0;
  } ram;

  struct EEPROM {
    explicit operator bool() const { return mode && size != 0; }

    string mode;
    u32 address = 0x200000;
    u32 size = 0;
    u8 rsda = 0;
    u8 wsda = 0;
    u8 wscl = 0;
  } eeprom;

  struct Peripherals {
    bool jcart = 0;
  } peripherals;
};

auto MegaDrive::analyze(std::vector<u8>& rom) -> string {
  if(rom.size() < 0x800) {
    print("[mia] Loading rom failed. Minimum expected rom size is 2048 (0x800) bytes. Rom size: ", rom.size(), " (0x", hex(rom.size()), ") bytes.\n");
    return {};
  }

  board = {};
  ram = {};
  eeprom = {};
  peripherals = {};

  auto hash = Hash::SHA256(rom).digest();
  analyzeStorage(rom, hash);
  analyzePeripherals(rom, hash);
  analyzeCopyProtection(rom, hash);
  analyzeRegion(rom, hash);

  std::vector<string> devices;
  string device = slice((const char*)&rom[0x190], 0, 16).trimRight(" ");
  if(device == "OJKRPTBVFCA") {
    //ignore erroneous device string used by Codemasters
    device = "";
  }
  for(auto& id : device) {
    if(id == '0');
    if(id == '4');
    if(id == '6');
    if(id == 'A');
    if(id == 'B');
    if(id == 'C') devices.push_back("Mega CD");
    if(id == 'D');
    if(id == 'F');
    if(id == 'G');
    if(id == 'J');
    if(id == 'K');
    if(id == 'L');
    if(id == 'M');
    if(id == 'P');
    if(id == 'R');
    if(id == 'T');
    if(id == 'V');
  }

  string domesticName;
  domesticName.resize(48);
  memory::copy(domesticName.get(), &rom[0x0120], domesticName.size());
  for(auto& c : domesticName) if(c < 0x20 || c > 0x7e) c = ' ';
  while(domesticName.find("  ")) domesticName.replace("  ", " ");
  domesticName.strip();

  string internationalName;
  internationalName.resize(48);
  memory::copy(internationalName.get(), &rom[0x0150], internationalName.size());
  for(auto& c : internationalName) if(c < 0x20 || c > 0x7e) c = ' ';
  while(internationalName.find("  ")) internationalName.replace("  ", " ");
  internationalName.strip();

  string serialNumber;
  serialNumber.resize(14);
  memory::copy(serialNumber.get(), &rom[0x180], serialNumber.size());
  for(auto& c : serialNumber) if(c < 0x20 || c > 0x7e) c = ' ';
  while(serialNumber.find("  ")) serialNumber.replace("  ", " ");
  serialNumber.strip();

  string s;
  s.append("game\n");
  s.append("  sha256: ", hash, "\n");
  s.append("  name:   ", Medium::name(location), "\n");
  s.append("  title:  ", Medium::name(location), "\n");
  s.append("  label:  ", domesticName, "\n");
  s.append("  label:  ", internationalName, "\n");
  s.append("  serial: ", serialNumber, "\n");
  s.append("  region: ", nall::merge(regions, ", "), "\n");
  if(!devices.empty())
  s.append("  device: ", nall::merge(devices, ", "), "\n");
  if(board)
  s.append("  board:  ", board, "\n");
  s.append("  board\n");

  if(domesticName == "Game Genie") {
    s.append("    memory\n");
    s.append("      type: ROM\n");
    s.append("      size: 0x", hex(rom.size()), "\n");
    s.append("      content: Program\n");
    s.append("    slot\n");
    s.append("      type: Mega Drive\n");
  } else if(internationalName == "Virtua Racing") {
    s.append("    memory\n");
    s.append("      type: ROM\n");
    s.append("      size: 0x", hex(rom.size()), "\n");
    s.append("      content: Program\n");
    s.append("    memory\n");
    s.append("      type: ROM\n");
    s.append("      size: 0x800\n");
    s.append("      content: SVP\n");
  } else {
    s.append("    memory\n");
    s.append("      type: ROM\n");
    s.append("      size: 0x", hex(rom.size()), "\n");
    s.append("      content: Program\n");
  }

  if(eeprom) {
    s.append("    memory\n");
    s.append("      address: 0x", hex(ram.address), "\n");
    s.append("      type: EEPROM\n");
    s.append("      size: 0x", hex(eeprom.size), "\n");
    s.append("      content: Save\n");
    s.append("      mode: ", eeprom.mode, "\n");
    s.append("      rsda: ", eeprom.rsda, "\n");
    s.append("      wsda: ", eeprom.wsda, "\n");
    s.append("      wscl: ", eeprom.wscl, "\n");
  } else if(ram) {
    s.append("    memory\n");
    s.append("      type: RAM\n");
    s.append("      address: 0x", hex(ram.address), "\n");
    s.append("      size: 0x", hex(ram.size), "\n");
    s.append("      content: Save\n");
    s.append("      mode: ", ram.mode, "\n");
    s.append("      enable: ", ram.enable, "\n");
  }

  if(peripherals.jcart) {
    s.append("    peripheral: J-Cart");
  }

  return s;
}

auto MegaDrive::analyzeRegion(std::vector<u8>& rom, string hash) -> void {
  string serial = slice((const char*)&rom[0x0180], 0, 14);

  int offset = 0;
  if(serial == "GM MK-1563 -00" && rom.size() == 4_MiB) {
    offset = 0x200000;
  }

  string region = slice((const char*)&rom[0x01f0 + offset], 0, 16).trimRight(" ");
  if(regions.empty()) {
    if(region == "JAPAN" ) regions.push_back("NTSC-J");
    if(region == "EUROPE") regions.push_back("PAL");
  }
  if(regions.empty()) {
    if(region.find("J")
    || region.find("K")) regions.push_back("NTSC-J");
    if(region.find("U")) regions.push_back("NTSC-U");
    if(region.find("E")) regions.push_back("PAL");
  }
  if(regions.empty() && region.size() == 1) {
    maybe<u8> bits;
    u8 field = region(0);
    if(field >= '0' && field <= '9') bits = field - '0';
    if(field >= 'A' && field <= 'F') bits = field - 'A' + 10;
    if(bits && *bits & 1) regions.push_back("NTSC-J");
    if(bits && *bits & 2);
    if(bits && *bits & 4) regions.push_back("NTSC-U");
    if(bits && *bits & 8) regions.push_back("PAL");
  }
  if(regions.empty()) {
    regions.insert(regions.end(), {"NTSC-J", "NTSC-U", "PAL"});
  }

  // Many PAL games have incorrect headers, so force PAL based on name
  if(location.ifind("(Europe)") || location.ifind("(PAL)")) {
    regions.clear();
    regions.push_back("PAL");
  }
}

auto MegaDrive::analyzeStorage(std::vector<u8>& rom, string hash) -> void {
  string serial = slice((const char*)&rom[0x0180], 0, 14);
  int offset = 0; 

  if(serial == "GM MK-1563 -00" && rom.size() == 4_MiB) {
    offset += 0x200000;
  }

  if(rom[0x01b0 + offset] == 'R' && rom[0x01b1 + offset] == 'A') {
    u32 ramFrom = 0;
    ramFrom |= rom[0x01b4 + offset] << 24;
    ramFrom |= rom[0x01b5 + offset] << 16;
    ramFrom |= rom[0x01b6 + offset] <<  8;
    ramFrom |= rom[0x01b7 + offset] <<  0;

    u32 ramTo = 0;
    ramTo |= rom[0x01b8 + offset] << 24;
    ramTo |= rom[0x01b9 + offset] << 16;
    ramTo |= rom[0x01ba + offset] <<  8;
    ramTo |= rom[0x01bb + offset] <<  0;

    if(!(ramFrom & 1) && !(ramTo & 1)) ram.mode = "upper";
    if( (ramFrom & 1) &&  (ramTo & 1)) ram.mode = "lower";
    if(!(ramFrom & 1) &&  (ramTo & 1)) ram.mode = "word";

    if(ram.mode == "upper") ram.size = (ramTo - ramFrom + 2) >> 1;
    if(ram.mode == "lower") ram.size = (ramTo - ramFrom + 2) >> 1;
    if(ram.mode == "word" ) ram.size = (ramTo - ramFrom + 1);

    ram.address = ramFrom & ~1;
  }

  //Buck Rogers: Countdown to Doomsday (USA, Europe)
  if(hash == "997cbd682bc7c0636302f07219d9152244c8ae06028fd7d91463d35756630ce5") {
    ram.mode = "lower";
    ram.size = 8192;
  }

  if(hash == "b6b1f9666adcccbefeb4bd67dbbbc666b96f4aee566bc459ce11b210f30950fe") {
    ram.mode = "lower";
    ram.size = 8192;
  }

  if(hash == "bba8186e38d0d0938a439bda4fc2325c1b2c9760a643717fa4f372ebf9058fc2") {
    ram.mode = "lower";
    ram.size = 32768;
  }

  if(hash == "27bdbb05279c52624f77e361e8a2bfb41623f4a63260104d3a89f44c8276adb2") {
    ram.mode = "lower";
    ram.size = 16384;
  }

  //Might and Magic: Gates to Another World (USA, Europe)
  if(hash == "d86b6d7381ef67ecb5391eddb6857bf9d15b1e402da6bfc42cb003186599cbff") {
    ram.mode = "lower";
    ram.size = 32768;
  }

  //Might and Magic III: Isles of Terra (USA) (Proto)
  if(hash == "ac08551ecd4c037211fca98359efcfe7c0b048880e82a474d5c5fcd157e33592") {
    ram.mode = "lower";
    ram.size = 32768;
  }

  if(hash == "e67d99837dc8861d6f538d36d893d80ebdfb338a5dfb4f5a7c46735d0b4f68aa") {
    ram.mode = "lower";
    ram.size = 8192;
  }

  if(hash == "9de38bd95d7ae8910fe5440651feafaef540ed743ea61925503dce6605192b0e") {
    ram.mode = "lower";
    ram.size = 8192;
  }

  if(hash == "dce28c858bb368d8095267e04a8bdff17d913787efd783352334b0dba1e480da") {
    ram.mode = "lower";
    ram.size = 8192;
  }

  if(hash == "ed68ec25c676f7b935414d07657b9721a6ec3b43cecf1bc9dc1d069d0a14e974") {
    ram.mode = "lower";
    ram.size = 32768;
  }

  if(hash == "26706ead54c450a98aac785e2d6dd66e36e0fe52c4980618b6fe7602b3a2623c") {
    ram.mode = "lower";
    ram.size = 32768;
  }

  if(hash == "30749097096807abf67cd1f7b2392f5789f5149ee33661e6d13113396f06a121") {
    ram.mode = "lower";
    ram.size = 8192;
  }

  //   $200001-$20ffff : 32 KiB lower SRAM
  if(serial == "GM T-172026-04" && rom.size() >= 3_MiB) {
    if(Hash::SHA256({&rom[0],2_MiB}).digest() == "2712d5233e7e8f50a5a0ed954c404c16dd4bc20321ac19035bc8d3b07be10b72") {
      if( Hash::SHA256({&rom[2_MiB],1_MiB}).digest() == "a912d184412f764cef828e36aa44868b1515bfa1730327acbe480c8b95179225") {
        // Matched high rom at offset $200000 (copy to $300000)
        rom.resize(4_MiB);
        memory::copy(&rom[3_MiB], &rom[2_MiB], 1_MiB);
        ram.enable = true;
      } else if(rom.size() == 4_MiB &&
          Hash::SHA256({&rom[3_MiB],1_MiB}).digest() == "a912d184412f764cef828e36aa44868b1515bfa1730327acbe480c8b95179225") {
        // Matched high ROM at offset $300000
        ram.enable = true;
      }
    }
  }

  //   $200001-$20ffff : 32 KiB lower SRAM
  if(serial == "GM T-172116-00" && rom.size() >= 3_MiB) {
    if(Hash::SHA256({&rom[0],2_MiB}).digest() == "979531ead09319a57ec6e3a892128782aa9713369ba4e400414ba0d26e6053cf") {
      if( Hash::SHA256({&rom[2_MiB],1_MiB}).digest() == "306cfa0e742cf6ee5adc1d544fccb2ef3ed3c19716055a4daceb25a2ad5aadcf") {
        // Matched high rom at offset $200000 (copy to $300000)
        rom.resize(4_MiB);
        memory::copy(&rom[3_MiB], &rom[2_MiB], 1_MiB);
        ram.enable = true;
      } else if(rom.size() == 4_MiB &&
          Hash::SHA256({&rom[3_MiB],1_MiB}).digest() == "306cfa0e742cf6ee5adc1d544fccb2ef3ed3c19716055a4daceb25a2ad5aadcf") {
        ram.enable = true;
      }
    }
  }

  // QuackShot Starring Donald Duck (World) (Rev A)
  // 512KiB ROM with non-standard wiring
  // A18 and A19 not connected, A20 wired as A19
  //   $000000-$0fffff : lower 256KiB mirrored 4 times
  //   $100000-$1fffff : upper 256KiB mirrored 4 times
  if(hash == "44c96f106b966d55131473ea6554522279953c73cf33e2ad34abc73f1bcc465d") {
    rom.resize(2_MiB);
    for(auto n : range(4)) memory::copy(&rom[1_MiB + (n * 256_KiB)], &rom[256_KiB], 256_KiB);
    for(auto n : range(4)) memory::copy(&rom[(n * 256_KiB)], &rom[0], 256_KiB);
  }

  if(hash == "637b400fe79830368feb52c3d21fd5badeddfe6cea08b7e07fa8f6d34822e5b8") {
    ram.mode = "lower";
    ram.size = 2_KiB;
  }

  //Barkley Shut Up and Jam 2 (USA) (Beta)
  if(hash == "3b94a16d93f8d6656a0d4f5e3370dffe510e3d985e20c26b71873beb5403dfd0") {
    ram.mode = "lower";
    ram.size = 2_KiB;
  }

  if(hash == "7d99fe9dd35dc5c9a124cefe60204f3c0cc74e81269c57e635e1029dd68274f7") {
    ram.mode = "lower";
    ram.size = 2_KiB;
  }

  //Bill Walsh College Football (USA, Europe)
  if(hash == "b90e9d7ecd74980c422ed72575a36d4d378302136faafbc365474e5d037b30fa") {
    eeprom.mode = "X24C01";
    eeprom.size = 128;
    eeprom.rsda = 7;
    eeprom.wsda = 7;
    eeprom.wscl = 6;
  }

  //Evander Holyfield's 'Real Deal' Boxing (World)
  if(hash == "b13f1e31bf6ba739e4cffd98374263b3421b3a61c4873e30dbc866198736e880") {
    eeprom.mode = "X24C01";
    eeprom.size = 128;
    eeprom.rsda = 0;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  if(hash == "81a30f887132792896796d0aebce628d7c092f3b2642b83bf2fc78f7c940ce34") {
    eeprom.mode = "X24C01";
    eeprom.size = 128;
    eeprom.rsda = 0;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  if(hash == "c2daef4bb84f6d4e52caf9a28d9f2561642d3b7e749dc62f12a2587ee77d1222") {
    eeprom.mode = "X24C01";
    eeprom.size = 128;
    eeprom.rsda = 0;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  if(hash == "2007029b0fb227feaa7ef2de7e189270e52c81bc291241a4b5130c78993bc7b9") {
    eeprom.mode = "X24C01";
    eeprom.size = 128;
    eeprom.rsda = 0;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  if(hash == "18920dea1147e1cc0fbafc0ee15524627c47f4211eebf14d4eff36d0b4d7e3f8") {
    eeprom.mode = "X24C01";
    eeprom.size = 128;
    eeprom.rsda = 0;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  //Honoo no Toukyuuji: Dodge Danpei (Japan)
  if(hash == "0d476b9f1c7245d408a2c1a6d22bc0f37e7fe3be9850b7d9c9fac5b18f616511") {
    eeprom.mode = "X24C01";
    eeprom.size = 128;
    eeprom.rsda = 0;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  //John Madden Football '93 (USA, Europe)
  if(hash == "8958d7d382aa99d91122564397a5aa438c26f4bab2c20626756f7802b2467624") {
    eeprom.mode = "X24C01";
    eeprom.size = 128;
    eeprom.rsda = 7;
    eeprom.wsda = 7;
    eeprom.wscl = 6;
  }

  //John Madden Football '93: Championship Edition (USA)
  if(hash == "cfb45fad6dada893ae2ac93eb5bbd36d2de6c5973430f4018cdcb1a53fdfdb12") {
    eeprom.mode = "X24C01";
    eeprom.size = 128;
    eeprom.rsda = 7;
    eeprom.wsda = 7;
    eeprom.wscl = 6;
  }

  if(hash == "98f36274e4d73feefaba0e812024a6cecda2d864a2cbed7363b9d357f2e6a582") {
    eeprom.mode = "X24C01";
    eeprom.size = 128;
    eeprom.rsda = 0;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  if(hash == "524e7e61c6096e920ca263a4ed208c002a4ef6cfc17bfda60bf9ecb63c975951") {
    eeprom.mode = "X24C01";
    eeprom.size = 128;
    eeprom.rsda = 7;
    eeprom.wsda = 7;
    eeprom.wscl = 6;
  }

  if(hash == "69a05a0f73bc6b3f5b5c7aff53bb0a1db8fab4af8eee0c84d92e503214a156a1") {
    eeprom.mode = "X24C01";
    eeprom.size = 128;
    eeprom.rsda = 7;
    eeprom.wsda = 7;
    eeprom.wscl = 6;
  }

  if(hash == "212c70be20c8a29f11c5392a06207e43c2bff07e716a4d3cbf2d046f684a3cef") {
    eeprom.mode = "X24C01";
    eeprom.size = 128;
    eeprom.rsda = 0;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  if(hash == "36303fc447c433ebc69c3d4df86c783c86b383e0acead1c19595f13269e248f5") {
    eeprom.mode = "X24C01";
    eeprom.size = 128;
    eeprom.rsda = 7;
    eeprom.wsda = 7;
    eeprom.wscl = 6;
  }

  if(hash == "390dcd13bbde5e5aab352c456c3ab7d40df60edaae65687cda4598cb1387a3d6") {
    eeprom.mode = "X24C01";
    eeprom.size = 128;
    eeprom.rsda = 0;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  if(hash == "553eb97741c52e2c3ce668960c1f70231514f7fa3532f7cadcf370bb28ff1efe") {
    eeprom.mode = "X24C01";
    eeprom.size = 128;
    eeprom.rsda = 0;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  //Wonder Boy in Monster World (USA, Europe)
  if(hash == "8d905c863b73a1522f6ea734d630beae1b824b9eecb63f899534c02efbde20fd" ||  
     hash == "6b2ac36f624f914ad26e32baa87d1253aea9dcfc13d2a5842ecdd2bd4a7a43b9") {
    eeprom.mode = "X24C01";
    eeprom.size = 128;
    eeprom.rsda = 0;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  //Wonder Boy V - Monster World III (Japan)
  if(hash == "d758864efa18da7a8a87dce32a5b61a8067fb60846696a9588956bc316e480f9") {
    eeprom.mode = "X24C01";
    eeprom.size = 128;
    eeprom.rsda = 0;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  if(hash == "5aa7e5ccb1931c688f4f0cadea5d4b41440c6c4bbaad83b6bab547ceede31c1d") {
    eeprom.mode = "X24C02";
    eeprom.size = 256;
    eeprom.rsda = 1;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  if(hash == "9ee77c144505a10940976bb48e32600c83d5910c737612868ff6088faf3eb7f4") {
    eeprom.mode = "X24C02";
    eeprom.size = 256;
    eeprom.rsda = 1;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  if(hash == "d90d4ca8d00b4dade6d21650da2264fa64016daa779215ac06adfc04da31d610") {
    eeprom.mode = "X24C02";
    eeprom.size = 256;
    eeprom.rsda = 1;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  if(hash == "a24174cdbe188efabda887f4c7ad492d0cb36b74265a90b2af8c2a5b480f4e7f") {
    eeprom.mode = "M24C02";
    eeprom.size = 256;
    eeprom.rsda = 0;
    eeprom.wsda = 0;
    eeprom.wscl = 8;
  }

  //Blockbuster World Video Game Championship II (USA)
  if(hash == "8bdd2fa68e70f727f6c86f8266ec703457e09c2940cbd8f82c3760e2177b88fe") {
    eeprom.mode = "M24C04";
    eeprom.size = 512;
    eeprom.rsda = 0;
    eeprom.wsda = 0;
    eeprom.wscl = 8;
  }

  if(hash == "5b735b443102f771bc7db49dcf34de640c10d212f5cb4af1251d956751f21072") {
    eeprom.mode = "M24C04";
    eeprom.size = 512;
    eeprom.rsda = 0;
    eeprom.wsda = 0;
    eeprom.wscl = 8;
  }

  if(hash == "d52223c45d0c29a00003a9782227b775b66640dbfc92bdb9346565c4f97b8cad") {
    eeprom.mode = "M24C08";
    eeprom.size = 1024;
    eeprom.rsda = 7;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  if(hash == "1b28d7f1a8eb4c43afa06de8ea98290368b6ec00ec0c1c16de27ce33d892a051") {
    eeprom.mode = "M24C08";
    eeprom.size = 1024;
    eeprom.rsda = 7;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  if(hash == "43e68f99620bb3dd0ff3b28d232ae43c5b6489716c4cde09725ab4b71704937e") {
    eeprom.mode = "M24C08";
    eeprom.size = 1024;
    eeprom.rsda = 7;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  //Micro Machines: Turbo Tournament '96 (Europe) (1.0)
  if(hash == "ec3b97adf166b2e4e9ef402ac79ce9d458a932996b7fd259cd55db81adb496a6") {
    eeprom.mode = "M24C16";
    eeprom.size = 2048;
    eeprom.rsda = 7;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  //Micro Machines: Turbo Tournament '96 (Europe) (1.1)
  if(hash == "77ff023aa9f88aeb1605d3060b1331b816752b12b64ff2fe95d4a9f3c5dff946") {
    eeprom.mode = "M24C16";
    eeprom.size = 2048;
    eeprom.rsda = 7;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  //Micro Machines 2: Turbo Tournament (Europe) (1.0)
  if(hash == "57fa3662f589929d180648090104f8c802894602a6f660755121cb44918f382c") {
    eeprom.mode = "M24C16";
    eeprom.size = 2048;
    eeprom.rsda = 7;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  //Micro Machines 2: Turbo Tournament (Europe) (1.1)
  if(hash == "9209241472f0e78f23405bb265c7c108c25413d9a01ec1455f4e2d17d80c188c") {
    eeprom.mode = "M24C16";
    eeprom.size = 2048;
    eeprom.rsda = 7;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  //NFL Quarterback Club '96 (USA, Europe)
  if(hash == "162edaaaf77a3ccdb693c46cf63fdd273eab31ac6b64bc2f450b0c09db9ceef7") {
    eeprom.mode = "M24C16";
    eeprom.size = 2048;
    eeprom.rsda = 0;
    eeprom.wsda = 0;
    eeprom.wscl = 8;
  }

  //Brian Lara Cricket '96 (Europe) (1.0)
  if(hash == "2de062b59934a4dc7a4bbc0a012b86a7674597be7ef04f8cb78d088cee8a9eee") {
    eeprom.mode = "M24C65";
    eeprom.size = 8192;
    eeprom.rsda = 7;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  //Brian Lara Cricket '96 (Europe) (1.1)
  if(hash == "1d36e581171c29cae09457954589916d9e0cfeee193a049f358be428fc7c6421") {
    eeprom.mode = "M24C65";
    eeprom.size = 8192;
    eeprom.rsda = 7;
    eeprom.wsda = 0;
    eeprom.wscl = 1;
  }

  if(hash == "52cc1c3e7abed5bb3887fe5a5af96a763a8072faad19a1042a61a2567026d705") {
    eeprom.mode = "M24C65";
    eeprom.size = 8192;
    eeprom.rsda = 0;
    eeprom.wsda = 0;
    eeprom.wscl = 8;
  }

  //Frank Thomas' Big Hurt Baseball (USA, Europe)
  if(hash == "8aa5b0aa8f550a42aa0dfe5c200dcf4bc344e9b114a0c056acced3374441ece0") {
    eeprom.mode = "M24C65";
    eeprom.size = 8192;
    eeprom.rsda = 0;
    eeprom.wsda = 0;
    eeprom.wscl = 8;
  }

  //Earth Defense ~ Earth Defend, The (USA, Taiwan) (En) (Unl)
  if(hash == "2552a6fd12772f650dd91b8a6686d1d423ccde640bb728611f3b6d8c74696e98") {
    board = "REALTEC";
  }

  //Funny World & Balloon Boy (USA) (Unl)
  if(hash == "8f36a8ea96bbb09f8d4a2d7efb77a3c3da9a69e14c8a714b40bcdb856da2ef97") {
    board = "REALTEC";
  }

  //Mallet Legend's Whac-a-Critter ~ Mallet Legend (USA, Taiwan) (En) (Unl)
  if(hash == "0e137267121d63408562dac226f692b70a5399e2e6d359b3e0e570ca011e16a0") {
    board = "REALTEC";
  }

  if(hash == "b04b9a1f4b17ec5251857cf0a689f442229eecadba96adc405b84343c36ad0db") {
    board = "REALTEC";
  }
}

auto MegaDrive::analyzePeripherals(std::vector<u8>& rom, string hash) -> void {
  if(hash == "43e68f99620bb3dd0ff3b28d232ae43c5b6489716c4cde09725ab4b71704937e") {
    peripherals.jcart = 1;
  }

  //Micro Machines: Turbo Tournament '96 (Europe) (1.0)
  if(hash == "ec3b97adf166b2e4e9ef402ac79ce9d458a932996b7fd259cd55db81adb496a6") {
    peripherals.jcart = 1;
  }

  //Micro Machines: Turbo Tournament '96 (Europe) (1.1)
  if(hash == "77ff023aa9f88aeb1605d3060b1331b816752b12b64ff2fe95d4a9f3c5dff946") {
    peripherals.jcart = 1;
  }

  //Micro Machines 2: Turbo Tournament (Europe) (1.0)
  if(hash == "57fa3662f589929d180648090104f8c802894602a6f660755121cb44918f382c") {
    peripherals.jcart = 1;
  }

  //Micro Machines 2: Turbo Tournament (Europe) (1.1)
  if(hash == "9209241472f0e78f23405bb265c7c108c25413d9a01ec1455f4e2d17d80c188c") {
    peripherals.jcart = 1;
  }

  //Pete Sampras Tennis (USA, Europe) (1.0)
  if(hash == "6e21848dd36d9a5843c73875f0a3eb59a23981d3d31a17c824664dc963ed7fa8") {
    peripherals.jcart = 1;
  }

  //Pete Sampras Tennis (USA, Europe) (1.1)
  if(hash == "f7aeb92a8f21b5dfd97ecfd907b8db49f0601dca1d32d78ee8f01e0b5c7d6fc7") {
    peripherals.jcart = 1;
  }

  //Pete Sampras Tennis (USA, Europe) (1.2)
  if(hash == "1a9e3daa0c6963754ab57ddd791b054989c89d89010f0d3ab846aec5842879a1") {
    peripherals.jcart = 1;
  }

  if(hash == "b10ca5fb33eec060b5b21d4c1960a38f2fd1f0048ae88018d7c19fc340b26c31") {
    peripherals.jcart = 1;
  }

  if(hash == "78705e4d3c91c8dc078fb61a08bf37c9c8e2f7ee9e9b13ddfe8279e54e6e9c6b") {
    peripherals.jcart = 1;
  }
}

auto MegaDrive::analyzeCopyProtection(std::vector<u8>& rom, string hash) -> void {
  if(hash == "e0a310c89961d781432715f71ce92d2d559fc272a7b46ea7b77383365b27ce21") {
    rom[0x0123e4] = 0x60;
    rom[0x0123e5] = 0x2a;
  }
}

}
