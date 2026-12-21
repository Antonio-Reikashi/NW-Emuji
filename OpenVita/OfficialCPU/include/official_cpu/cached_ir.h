// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>
#include <dynarmic/frontend/A32/a32_location_descriptor.h>
#include <dynarmic/ir/basic_block.h>
#include <dynarmic/ir/opcodes.h>

namespace official_cpu {
struct State {
    std::array<uint32_t, 16> r{};
    std::array<uint32_t, 64> ext{};
    uint32_t cpsr = 0x10, fpscr = 0;
    std::array<uint32_t,4> cp15{};
    bool check = false;
};
struct Unsupported : std::runtime_error {
    uint32_t pc;
    uint32_t guest_pc;
    size_t ir_index;
    Unsupported(uint32_t pc, size_t index, const std::string& operation);
    Unsupported(uint32_t pc, uint32_t guest_pc, size_t index, const std::string& operation);
};
struct MemoryFault : std::runtime_error {
    uint32_t address;
    explicit MemoryFault(uint32_t address);
};
struct Operand { uint64_t value = 0; bool immediate = true; };
struct RuntimeValue { uint64_t lo = 0, hi = 0; uint32_t flags = 0; bool carry = false, overflow = false; uint16_t active_bits = 128; };
struct MemoryAccess {
    virtual ~MemoryAccess() = default;
    virtual uint64_t read(uint32_t address, unsigned bytes) const = 0;
    virtual void write(uint32_t address, uint64_t value, unsigned bytes) = 0;
    virtual std::optional<uint32_t> read_code(uint32_t address) const = 0;
    virtual bool supports_exclusive() const { return false; }
    virtual uint64_t read_exclusive(uint32_t,unsigned) { throw std::runtime_error("Exclusive memory access unavailable"); }
    virtual bool write_exclusive(uint32_t,uint64_t,unsigned) { throw std::runtime_error("Exclusive memory access unavailable"); }
    virtual void clear_reservation() {}
};
struct Operation {
    Dynarmic::IR::Opcode opcode;
    std::array<Operand, 4> args{};
    bool floating_point = false;
};
struct Program {
    uint32_t start = 0, end = 0;
    uint64_t descriptor = 0;
    uint64_t end_descriptor = 0;
    bool writes_bx = false;
    bool uses_fp = false;
    bool uses_exclusive = false;
    size_t guest_instructions = 0;
    Dynarmic::IR::Cond condition = Dynarmic::IR::Cond::AL;
    Dynarmic::IR::LocationDescriptor condition_failed{0};
    Dynarmic::IR::Terminal terminal;
    std::vector<Operation> ops;
};
class Engine {
public:
    explicit Engine(size_t memory_size);
    explicit Engine(MemoryAccess& memory);
    State state;
    std::atomic<bool> stop_requested{false};
    bool optimize = true;
    std::optional<uint32_t> supervisor_call;
    uint64_t translations = 0, cache_hits = 0, executed_ir = 0;
    void write(uint32_t address, uint64_t value, unsigned bytes);
    uint64_t read(uint32_t address, unsigned bytes) const;
    std::optional<uint32_t> read_code(uint32_t address) const;
    void load32(uint32_t address, const std::vector<uint32_t>& words);
    void load16(uint32_t address, const std::vector<uint16_t>& words);
    void invalidate(uint32_t address, size_t length);
    void clear_exclusive();
    std::shared_ptr<const Program> translate(bool single_step = false);
    static Program lower(const Dynarmic::IR::Block& block,
        const std::unordered_map<const Dynarmic::IR::Inst*,uint32_t>* origins = nullptr);
    static bool supports(Dynarmic::IR::Opcode opcode);
    void execute(const Program& program);
    size_t run(size_t block_budget, bool single_step = false);
    size_t cache_size() const { return cache.size(); }
private:
    std::vector<uint8_t> memory;
    MemoryAccess* external_memory = nullptr;
    struct Reservation {uint32_t address;unsigned bytes;uint64_t expected;};
    std::optional<Reservation> reservation;
    std::vector<RuntimeValue> scratch;
    std::unordered_map<uint64_t, std::shared_ptr<Program>> cache;
    void apply_location(Dynarmic::IR::LocationDescriptor location);
    void terminal(const Dynarmic::IR::Terminal& term);
};
bool condition_passed(Dynarmic::IR::Cond cond, uint32_t cpsr);
}
