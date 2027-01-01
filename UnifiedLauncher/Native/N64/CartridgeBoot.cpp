// SPDX-License-Identifier: ISC
#include <n64/n64.hpp>

namespace ares::Nintendo64 {

auto rendererAvailable() -> bool {
#if defined(VULKAN)
    return vulkan.enable;
#else
    return false;
#endif
}

auto rendererScale(unsigned scale) -> bool {
#if defined(VULKAN)
    if (!vulkan.enable || !vulkan.implementation || scale == vulkan.internalUpscale) return true;
    if ((rdp.command.current & ~7) < (rdp.command.end & ~7)) return false;
    vi.unload();
    option("Quality", scale >= 4 ? "UHD" : scale >= 2 ? "HD" : "SD");
    vulkan.rescale();
    vi.load(system.node);
    Thread thread{};
    for (u32 index = 0; index < 14; ++index) {
        if (index != 4) vulkan.writeWord(index, vi.readWord(index * 4, thread));
    }
#endif
    return true;
}

auto System::bootCartridgeHLE(bool reset) -> void {
    if (!cartridge.node) return;

    pif.mainHLE();
    for (unsigned index = 0; index < 16; ++index) cic.readNibble();
    pif.state = PIF::Run;
    pif.io.romLockout = 1;
    pif.io.resetEnabled = 1;
    pif.joyInit();

    auto& registers = cpu.ipu.r;
    registers[20].u64 = region() == System::Region::NTSC ? 1 : 0;
    registers[21].u64 = reset ? 1 : 0;
    registers[22].u64 = cic.seed;
    registers[23].u64 = 1;
    registers[11].u64 = 0xffff'ffff'a400'0040ULL;
    registers[31].u64 = 0xffff'ffff'a400'1550ULL;
    cpu.setControlRegister(12, 0x34000000);
    cpu.setControlRegister(16, 0x7006e463);

    Thread busCycle{};
    ri.io.currentLoaded = 1;
    ri.io.select = 0x14;
    ri.io.refresh = 0x00063634;
    for (unsigned index = 0; index < 4; ++index) {
        auto& chip = rdram.chips[index];
        if (!chip.present) continue;
        chip.writeDelay = 1;
        rdram.writeRegister(chip, 1, index << 27);
        rdram.writeRegister(chip, 3, 0x82000000 | rdram.encodeCCI(chip.ccHigh));
    }

    const auto header = cartridge.rom.read<Word>(0);
    for (unsigned index = 0; index < 4; ++index) {
        pi.writeWord(0x04600014 + index * 4, header >> (index * 8), busCycle);
    }
    vi.writeWord(0x0440000c, 1023, busCycle);
    for (unsigned offset = 0x40; offset < 0x1000; offset += 4) {
        rsp.dmem.write<Word>(offset, cartridge.rom.read<Word>(offset));
    }
    cpu.pipeline.setPc(registers[11].u64);
#if defined(VULKAN)
    if (_vulkanNeedsLoad) {
        vulkan.load(node);
        _vulkanNeedsLoad = false;
    }
#endif
}

}
