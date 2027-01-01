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
def swap(text, old, new):
    if text.count(old) != 1:
        raise ValueError('Expected one match: ' + old)
    return text.replace(old, new)


def cpu_source(text):
    text = delete_block(text, '  if constexpr(Accuracy::CPU::Recompiler)')
    for anchor in ('auto CPU::main()', 'auto CPU::gdbPoll()', 'auto CPU::instruction()', 'auto CPU::instructionPrologue('):
        text = delete_block(text, anchor)
    text = text.replace('#include <nall/gdb/server.hpp>\n', '')
    text = swap(text, """  if(!queue.insert(event, clocks)) return;
  s64 queueDelta = queue.timeToNextEvent();
  if(queueDelta < 0) queueDelta = 0;
  s64 queueTarget = Thread::clock + queueDelta;
""", """  if(!queue.insert(event, clocks + sliceClock)) return;
  s64 queueTarget = (s64)queue.timeToNextEvent() - 1;
""")
    text = swap(text, '  auto clocks = pendingCount();\n', '  auto clocks = pendingCount();\n  forceSynchronize();\n')
    text = swap(text, '  countClock = 0;\n', '  countClock = 0;\n  sliceClock = 0;\n')
    for unit in ('vi', 'ai', 'rsp', 'rdp', 'pif'):
        text = swap(text, f'  {unit}.main();\n', f'  if({unit}.clock < 0) {unit}.main();\n')
    text = swap(text, 'auto CPU::setInterruptPending(', """auto CPU::main() -> void {
  for(idleBudget = 4'000'000; !vi.refreshed && idleBudget;) {
    if(attention()) {
      --idleBudget;
    } else {
      jitClockTarget = quietClocks();
      do {
        sliceClock = Thread::clock;
        instruction();
      } while(--idleBudget && Thread::clock <= jitClockTarget);
    }
    synchronize();
  }
  vi.refreshed = false;
}

auto CPU::quietClocks() const -> s64 {
  s64 clocks = min(min(vi.clock, ai.clock), min(rdp.clock, pif.clock));
  if(!rsp.idle()) clocks = min(clocks, rsp.clock + RSP::Slice);
  clocks = min(clocks, (s64)queue.timeToNextEvent() - 1);
  if(s64 timer = (scc.compare - scc.count) & CountMask) clocks = min(clocks, timer * 2 - 1);
  return clocks;
}

auto CPU::attention() -> bool {
  if(auto interrupts = scc.cause.interruptPending & scc.status.interruptMask) {
    if(scc.status.interruptEnable && !scc.status.exceptionLevel && !scc.status.errorLevel) {
      debugger.interrupt(scc.cause.interruptPending);
      step(1 * 2);
      exception.interrupt();
      return true;
    }
  }
  if(scc.nmiPending) {
    debugger.nmi();
    step(1 * 2);
    exception.nmi();
    return true;
  }
  if(scc.sysadFrozen) {
    step(1 * 2);
    return true;
  }
  return false;
}

auto CPU::skipIdleLoop(u64 address) -> void {
  if((address & 31) == 28 || address - 0xffff'ffff'8000'0000ull > 0x03ef'ffff || !context.bigEndian()) return;
  const u32 paddr = (u32)address & 0x3eff'ffff;
  auto& line = icache.line(address);
  if(!line.hit(paddr) || line.read(paddr + 4)) return;
  const s64 room = (jitClockTarget - Thread::clock) / 4;
  const s64 turns = min(room, (s64)(idleBudget / 2));
  if(turns <= 0) return;
  step(turns * 4);
  idleBudget -= turns * 2;
}

auto CPU::instruction() -> void {
  const u64 address = ipu.pc;
  u32 word;
  if(likely(address - 0xffff'ffff'8000'0000ull <= 0x03ef'ffff && !(address & 3) && context.bigEndian())) {
    step(1 * 2);
    word = icache.fetch(address, (u32)address & 0x3eff'ffff, *this);
  } else {
    auto access = devirtualize<Read, Word>(address);
    if(!access) return;
    auto data = fetch(access);
    if(!data) return;
    word = *data;
  }
  if(word == 0x1000'ffff && !pipeline.state) skipIdleLoop(address);
  pipeline.begin();
  decoderEXECUTE(word);
  instructionEpilogue<0>();
  pipeline.end();
}

auto CPU::setInterruptPending(""")
    return re.sub(r'^.*(?:#include "recompiler|Queue::GDB_Poll).*\n', '', text, flags=re.M)


edit('cpu/cpu.cpp', cpu_source)
edit('cpu/cpu.hpp', lambda text: swap(swap(swap(text,
    '  auto instruction() -> bool;\n', '  auto instruction() -> void;\n  auto attention() -> bool;\n  auto quietClocks() const -> s64;\n  auto skipIdleLoop(u64 address) -> void;\n'),
    '  auto instructionPrologue(u64 address, u32 instruction) -> void;\n', ''),
    '  s64 countClock = 0;\n', '  s64 countClock = 0;\n  s64 sliceClock = 0;\n  u32 idleBudget = 0;\n'))
for path in ('memory/bus.hpp', 'mi/bus.hpp'):
    edit(path, lambda text: text.replace('cpu.scc.sysadFrozen = true;', 'cpu.scc.sysadFrozen = true;\n  cpu.forceSynchronize();'))
edit('pi/bus.hpp', lambda text: swap(text, 'return queue.remove(Queue::PI_BUS_Write);', 'return queue.remove(Queue::PI_BUS_Write) - cpu.sliceClock;'))


def rsp_source(text):
    text = delete_block(text, '  if constexpr(Accuracy::RSP::Recompiler)')
    text = delete_block(text, 'auto RSP::instruction()')
    text = swap(text, '  debugger.instruction();\n', '')
    text = swap(text, 'auto RSP::instructionPrologue(', """auto RSP::planInstruction(Plan& plan, u32 word, u32 next) -> void {
  plan.word = word;
  plan.next = next;
  pipeline.current = {};
  const OpInfo op0 = decoderEXECUTE(word), op1 = decoderEXECUTE(next);
  pipeline.issue(op0);
  plan.single = pipeline.current;
  plan.paired = !op0.branch() && canDualIssue(op0, op1);
  pipeline.issue(op1);
  plan.both = pipeline.current;
  pipeline.current = {};
  plan.known = true;
}

auto RSP::settle(Thread& thread) -> void {
  if(&thread != &cpu || Thread::clock >= cpu.sliceClock) return;
  const s64 elapsed = cpu.sliceClock;
  Thread::clock -= elapsed;
  rdp.clock -= elapsed;
  main();
  Thread::clock += elapsed;
  rdp.clock += elapsed;
}

auto RSP::instruction() -> void {
  const u32 word = imem.read<Word>(ipu.pc), next = imem.read<Word>(ipu.pc + 4);
  auto& plan = plans[ipu.pc >> 2 & 1023];
  if(unlikely(!plan.known || plan.word != word || plan.next != next)) planInstruction(plan, word, next);
  const bool paired = plan.paired && !pipeline.singleIssue;
  instructionPrologue(word);
  branch.begin();
  pipeline.begin();
  interpreterEXECUTE();
  if(paired) {
    instructionEpilogue<0>(0);
    instructionPrologue(next);
    branch.begin();
    interpreterEXECUTE();
  }
  pipeline.end(paired ? plan.both : plan.single);
  instructionEpilogue<0>(0);

  step(pipeline.clocks);
  profile.cycles += pipeline.clocks;
  pipeline.clocksTotal += pipeline.clocks;
}

auto RSP::instructionPrologue(""")
    return text.replace('#include "recompiler.cpp"\n', '')


edit('rsp/rsp.cpp', rsp_source)
edit('rdp/io.cpp', lambda text: re.sub(
    r'(auto RDP::((?:read|write)Word)\(.*Thread& thread\).*\{\n)', r'\1  rsp.settle(thread);\n', text))
edit('rsp/rsp.hpp', lambda text: swap(swap(swap(delete_block(text, '    auto end() -> void {\n      readGPR'),
    '    struct : Stage {\n', '    struct Current : Stage {\n'),
    '    auto stall() -> void {\n', '''    auto end(const Current& stage) -> void {
      const u32 written = previous[0].rWrite | previous[1].rWrite;
      const u32 vectors = previous[0].vWrite | previous[1].vWrite | previous[2].vWrite;
      if((stage.rRead & written) | (stage.vRead & vectors) | (u32)(stage.store & previous[1].load)) {
        readGPR(stage.rRead);
        readVR(stage.vRead);
        if(stage.store) store();
      }
      singleIssue = stage.branch;
      previous[2] = previous[1];
      previous[1] = previous[0];
      previous[0] = stage;
      clocks += 3;
    }

    auto stall() -> void {
'''),
    '  } pipeline;\n', '  } pipeline;\n\n  struct Plan {\n    u32 word, next;\n    bool known, paired;\n    Pipeline::Current single, both;\n  } plans[1024];\n  auto planInstruction(Plan& plan, u32 word, u32 next) -> void;\n  static constexpr s64 Slice = 512;\n  auto idle() const -> bool { return status.halted && !dma.busy.read && !dma.busy.write; }\n  auto settle(Thread& thread) -> void;\n'))
for path in ('cpu/debugger.cpp', 'cpu/serialization.cpp', 'rsp/serialization.cpp', 'rsp/dma.cpp', 'memory/bus.hpp', 'pi/dma.cpp'):
    edit(path, lambda text: re.sub(r'^.*\brecompiler\..*\n', '', text, flags=re.M))
edit('rsp/io.cpp', lambda text: swap(re.sub(
    r'(auto RSP::(?:Status::)?((?:read|write)Word)\(.*Thread& thread\).*\{\n)',
    r'\1  rsp.settle(thread);\n', text.replace('recompiler.invalidate(address & 0xfff), ', '')),
    '  debugger.ioSCC(Write, address, data);\n', '  cpu.forceSynchronize();\n  debugger.ioSCC(Write, address, data);\n'))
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
    quality = 'vulkan.outputUpscale = vulkan.supersampleScanout ? 1 : vulkan.internalUpscale;'
    if text.count(quality) != 1:
        raise SystemExit('N64 quality option not found')
    text = text.replace(quality, 'vulkan.outputUpscale = vulkan.supersampleScanout ? 1 : vulkan.internalUpscale > 2 ? 2 : vulkan.internalUpscale;')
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
    (shadow / 'vulkan/vulkan.hpp').write_text(swap((vulkan / 'vulkan.hpp').read_text(), '  auto unload() -> void;\n', '  auto unload() -> void;\n  auto rescale() -> void;\n'))
    renderer = (vulkan / 'vulkan.cpp').read_text()
    renderer = renderer.replace('#include "rdp_device.hpp"', '#include "rdp_device.hpp"\nextern "C" PFN_vkGetInstanceProcAddr NWN64VulkanLoader();')
    renderer = renderer.replace('init_loader(nullptr)', 'init_loader(NWN64VulkanLoader())')
    renderer = renderer.replace('rdram.hidden.data = nullptr;', 'rdram.hidden.data = rdram.hiddenStorage.data();')
    steps = 'options.downscale_steps = supersampleScanout ? 16 : 0;'
    if renderer.count(steps) != 1:
        raise SystemExit('N64 scan-out option not found')
    renderer = renderer.replace(steps, 'options.downscale_steps = supersampleScanout ? 16 : internalUpscale > outputUpscale ? 1 : 0;')
    renderer = swap(renderer, '  ~Implementation();\n\n', '  ~Implementation();\n  auto start(u8* data, u32 size) -> void;\n\n')
    renderer = swap(renderer, '  device.init_frame_contexts(3);\n', '''  device.init_frame_contexts(3);
  start(data, size);
}

auto Vulkan::Implementation::start(u8* data, u32 size) -> void {
''')
    renderer = swap(renderer, 'auto Vulkan::render() -> bool {', '''auto Vulkan::rescale() -> void {
  if(!implementation) return;
  auto& self = *implementation;
  self.endCount = self.scanoutCount;
  self.device.wait_idle();
  const size_t size = self.processor->get_hidden_rdram_size();
  std::vector<u8> hidden(size);
  memcpy(hidden.data(), self.processor->begin_read_hidden_rdram(), size);
  self.scanout = {};
  delete self.processor;
  self.processor = nullptr;
  self.device.wait_idle();
  self.start(rdram.ram.data, rdram.ram.size);
  if(!self.processor) {
    unload();
    enable = false;
    return;
  }
  rdram.hidden.data = (u8*)self.processor->begin_read_hidden_rdram();
  memcpy(rdram.hidden.data, hidden.data(), size);
  self.processor->end_write_hidden_rdram();
}

auto Vulkan::render() -> bool {''')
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
    for old, new in [
        ('caps.max_num_tile_instances = options.upscaling_factor * options.upscaling_factor * Limits::MaxTileInstances;',
         'caps.max_num_tile_instances = std::min(options.upscaling_factor * options.upscaling_factor, 8u) * Limits::MaxTileInstances;'),
        ('info.size = sizeof(TileRasterWork) * Limits::MaxStaticRasterizationStates * caps.max_num_tile_instances;',
         'info.size = sizeof(TileRasterWork) * Limits::MaxStaticRasterizationStates / (options.upscaling_factor >= 4 ? 2 : 1) * caps.max_num_tile_instances;'),
        ('\tif (!caps.ubershader)\n\t\tstream.max_shaded_tiles += num_tiles;',
         '\tif (!caps.ubershader && caps.upscaling >= 4 && stream.max_shaded_tiles + num_tiles > caps.max_num_tile_instances)\n'
         '\t\tflush_queues();\n\tif (!caps.ubershader)\n\t\tstream.max_shaded_tiles += num_tiles;'),
        ('stream.static_raster_state_cache.full() ||',
         'stream.static_raster_state_cache.full() ||\n\t\t\t(caps.upscaling >= 4 && stream.static_raster_state_cache.size() * 2 >= Limits::MaxStaticRasterizationStates) ||'),
        ('(stream.max_shaded_tiles + caps.max_tiles_x * caps.max_tiles_y > caps.max_num_tile_instances);',
         'caps.upscaling < 4 && (stream.max_shaded_tiles + caps.max_tiles_x * caps.max_tiles_y > caps.max_num_tile_instances);'),
    ]:
        if renderer.count(old) != 1:
            raise SystemExit('N64 renderer limit not found: ' + old)
        renderer = renderer.replace(old, new)
    (output / 'N64Renderer.cpp').write_text(renderer)
edit('controller/gamepad/gamepad.cpp', lambda text: swap(text,
    '        if (banks < 1) {\n          banks = 1;\n        } else if (banks > 62) {\n          banks = 62;\n        }\n',
    '        banks = system.controllerPakBankCount;\n'))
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
