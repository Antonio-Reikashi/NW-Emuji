#!/usr/bin/env python3
from pathlib import Path
import re
import shutil
import sys

vendor, output = map(Path, sys.argv[1:3])
with_vulkan = '--vulkan' in sys.argv[3:]
shadow = output / 'n64'
if shadow.exists():
    shutil.rmtree(shadow)
shutil.copytree(vendor / 'ares/n64', shadow, ignore=shutil.ignore_patterns(
    'vulkan', 'recompiler*.cpp', 'CMakeLists.txt', 'GNUmakefile',
))


def edit(path, transform):
    path = shadow / path
    old = path.read_text()
    new = transform(old)
    if new == old:
        raise ValueError(f'No change in {path}')
    path.write_text(new)


def delete_block(text, anchor):
    start = text.index(anchor)
    braces = 0
    for pos in range(text.index('{', start), len(text)):
        if text[pos] == '{':
            braces += 1
        elif text[pos] == '}':
            braces -= 1
            if braces == 0:
                return text[:start] + text[pos + 1:]
    raise ValueError(anchor)


for unit in ('cpu', 'rsp'):
    def strip_recompiler(text):
        start = text.index('  struct Recompiler :')
        end = text.index('  } recompiler{*this};', start) + len('  } recompiler{*this};')
        return text[:start] + text[end:]

    edit(f'{unit}/{unit}.hpp', strip_recompiler)

edit('n64.hpp', lambda text: text.replace('#include <nall/recompiler/generic/generic.hpp>\n', ''))
edit('accuracy.hpp', lambda text: text.replace(
    '0 | Reference | !recompiler::generic::supported', 'true',
))
def cpu_source(text):
    text = delete_block(text, '  if(Accuracy::CPU::Recompiler &&')
    text = delete_block(text, '  if constexpr(Accuracy::CPU::Recompiler)')
    text = delete_block(text, '  if(GDB::server.hasClient())')
    text = delete_block(text, 'auto CPU::gdbPoll()')
    text = text.replace('#include <nall/gdb/server.hpp>\n', '')
    text = text.replace(
        'while(!vi.refreshed && GDB::server.reportPC(ipu.pc & 0xFFFFFFFF))',
        "for(u32 instructions = 0; !vi.refreshed && instructions < 4'000'000; ++instructions)",
    )
    return re.sub(r'^.*(?:#include "recompiler|Queue::GDB_Poll|gdbPoll\(\)).*\n', '', text, flags=re.M)


edit('cpu/cpu.cpp', cpu_source)


def rsp_source(text):
    text = delete_block(text, '  if(Accuracy::RSP::Recompiler &&')
    text = text.replace('\n else {', '\n  {')
    text = delete_block(text, '  if constexpr(Accuracy::RSP::Recompiler)')
    return text.replace('#include "recompiler.cpp"\n', '')


edit('rsp/rsp.cpp', rsp_source)
for path in ('cpu/debugger.cpp', 'cpu/serialization.cpp', 'rsp/serialization.cpp', 'rsp/dma.cpp', 'memory/bus.hpp', 'pi/dma.cpp'):
    edit(path, lambda text: re.sub(r'^.*\brecompiler\..*\n', '', text, flags=re.M))
edit('rsp/io.cpp', lambda text: text.replace('recompiler.invalidate(address & 0xfff), ', ''))
edit('rdram/rdram.hpp', lambda text: text.replace(
    '  HiddenRAM hidden;', '  std::vector<u8> hiddenStorage;\n  HiddenRAM hidden;',
))
edit('rdram/rdram.cpp', lambda text: text.replace(
    '  debugger.load(node);',
    '  hiddenStorage.assign(ram.size / 2, 3);\n  hidden.data = hiddenStorage.data();\n  debugger.load(node);',
).replace(
    '  ram.reset();', '  hidden.data = nullptr;\n  hiddenStorage.clear();\n  ram.reset();',
).replace(
    '    ram.fill();', '    ram.fill();\n    std::fill(hiddenStorage.begin(), hiddenStorage.end(), 3);',
))
edit('cpu/memory.cpp', lambda text: re.sub(r'^.*GDB::server\..*\n', '', text, flags=re.M))
edit('cpu/exceptions.cpp', lambda text: re.sub(r'^.*GDB::server\..*\n', '', text, flags=re.M))


def system_source(text):
    text = delete_block(text, 'auto System::initDebugHooks')
    text = delete_block(text, '  if(name == "Recompiler")')
    text = delete_block(text, '  if constexpr(Accuracy::CPU::Recompiler || Accuracy::RSP::Recompiler)')
    if not with_vulkan:
        text = delete_block(text, '  if(_vulkanNeedsLoad)')
    text = re.sub(r'^.*(?:initDebugHooks\(\)|<nall/gdb/server\.hpp>).*\n', '', text, flags=re.M)
    return text.replace('  if(model() == Model::Aleck64) aleck64.power(reset);',
                        '  if(model() == Model::Aleck64) aleck64.power(reset);\n  bootCartridgeHLE(reset);')


edit('system/system.cpp', system_source)
edit('system/system.hpp', lambda text: text.replace('initDebugHooks()', 'bootCartridgeHLE(bool reset)'))
edit('pif/pif.cpp', lambda text: (
    text[:text.index('  if(Model::Aleck64())')] + text[text.index('  ram.fill();'):]
))
if with_vulkan:
    def restore_video_registers(text):
        anchor = '  serialize(s, synchronize);\n  return true;'
        if text.count(anchor) != 1:
            raise ValueError('Missing N64 state restoration hook')
        return text.replace(anchor, '''  serialize(s, synchronize);
  if(vulkan.enable) {
    Thread thread{};
    for(u32 index = 0; index < 14; ++index) {
      if(index != 4) vulkan.writeWord(index, vi.readWord(index * 4, thread));
    }
  }
  return true;''')

    edit('system/serialization.cpp', restore_video_registers)
    vulkan = vendor / 'ares/n64/vulkan'
    (shadow / 'vulkan').mkdir()
    shutil.copyfile(vulkan / 'vulkan.hpp', shadow / 'vulkan/vulkan.hpp')
    renderer = (vulkan / 'vulkan.cpp').read_text()
    renderer = renderer.replace('#include "rdp_device.hpp"', '#include "rdp_device.hpp"\nextern "C" PFN_vkGetInstanceProcAddr NWN64VulkanLoader();')
    renderer = renderer.replace('init_loader(nullptr)', 'init_loader(NWN64VulkanLoader())')
    renderer = renderer.replace('rdram.hidden.data = nullptr;', 'rdram.hidden.data = rdram.hiddenStorage.data();')
    (shadow / 'vulkan/vulkan.cpp').write_text(renderer)

    parallel = vulkan / 'parallel-rdp'
    volk = (parallel / 'volk/volk.h').read_text()
    functions = re.findall(r'^extern PFN_vk\w+ (vk\w+);', volk, flags=re.M)
    if len(functions) < 100:
        raise ValueError('Missing Vulkan function-pointer declarations')
    functions += re.findall(r'^(?:VkResult|VkInstance|VkDevice|uint32_t|void) (volk\w+)\(', volk, flags=re.M)
    (output / 'N64VolkPrefix.h').write_text('\n'.join(f'#define {name} nw_n64_{name}' for name in sorted(set(functions))) + '\n')
    (output / 'N64Volk.c').write_text(delete_block((parallel / 'volk/volk.c').read_text(), 'VkResult volkInitialize(void)'))

    context = (parallel / 'vulkan/context.cpp').read_text()
    start = context.index('bool Context::init_loader(')
    context = context[:start] + delete_block(context[start:], '\tif (!addr)')
    context = context.replace('\tinstance_proc_addr = addr;', '\tif (!addr) return false;\n\tinstance_proc_addr = addr;')
    (output / 'N64VulkanContext.cpp').write_text(context)
    graphics = (parallel / 'parallel-rdp/rdp_device.cpp').read_text()
    graphics = delete_block(graphics, '\tif (const char *env = getenv("PARALLEL_RDP_DUMP_PATH"))')
    graphics = graphics.replace(
        '\t\tbool allow_memory_host = true;\n\t\tif (const char *env = getenv("PARALLEL_RDP_ALLOW_EXTERNAL_HOST"))\n\t\t\tallow_memory_host = strtol(env, nullptr, 0) > 0;',
        '\t\tconst bool allow_memory_host = false;',
    )
    (output / 'N64GraphicsDevice.cpp').write_text(graphics)
    video = (parallel / 'parallel-rdp/video_interface.cpp').read_text()
    video = video.replace('horizontal_buffer_info.domain = Vulkan::BufferDomain::LinkedDeviceHost;',
                          'horizontal_buffer_info.domain = Vulkan::BufferDomain::Device;')
    (output / 'N64VideoInterface.cpp').write_text(video)
    renderer = (parallel / 'parallel-rdp/rdp_renderer.cpp').read_text()
    renderer = renderer.replace('gpu.init(device, Vulkan::BufferDomain::LinkedDeviceHostPreferDevice, nullptr);',
                                'gpu.init(device, Vulkan::BufferDomain::Device, nullptr);')
    (output / 'N64Renderer.cpp').write_text(renderer)
edit('cartridge/cartridge.cpp', lambda text: text.replace('isviewer.tracer->setTerminal(true);', 'isviewer.tracer->setTerminal(false);'))
text = (vendor / 'mia/medium/nintendo-64.cpp').read_text()
first = text[text.index('auto Nintendo64::ipl2checksum'):text.index('auto Nintendo64::load(')]
analysis = text[text.index('auto Nintendo64::cic_detect'):]
analysis = delete_block(analysis, '  if (cic == "")')
analysis = analysis.replace(
    'string cic = cic_detect({&data[0x40], 0xfc0});',
    'string cic = cic_detect({&data[0x40], 0xfc0});\n'
    '  if(!cic) return {};\n'
    '  const auto sha256 = Hash::SHA256(data).digest();',
)
analysis = analysis.replace('Medium::name(location)', '"Nintendo 64"')
analysis = re.sub(r's\s*\+=\s*\{([^;]+)\};', r's.append(\1);', analysis)
analysis = re.sub(r's\s*\+=\s*("(?:\\.|[^"\\])*");', r's.append(\1);', analysis)
declaration = '''struct Nintendo64 {
  auto analyze(std::vector<u8>& rom) -> string;
  auto cic_detect(std::span<const u8> ipl3) -> string;
  auto ipl2checksum(u32 seed, std::span<const u8> rom) -> u64;
};
'''
(output / 'N64Analyzer.inc').write_text(
    '// SPDX-License-Identifier: ISC\nnamespace NWClassicAnalyze {\n'
    + declaration + first + analysis + '\n}\n'
)
