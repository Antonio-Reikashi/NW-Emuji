
auto CIC::cmdCompare() -> void {   
}

auto CIC::challenge(n4 mem[30]) -> void {
  for(u32 address : range(30))
    mem[address] = ~mem[address];
}

auto CIC::cmdChallenge() -> void {
  if(state == Run) {
    fifo.writeNibble(0xa);
    fifo.writeNibble(0xa);
    state = Challenge;
  }
  if(state == Challenge && fifo.size() == 30*4) {
    n4 data[30];
    for (auto i : range(30)) data[i] = fifo.readNibble();
    challenge(data);
    fifo.write(0); // write 0 bit
    for (auto i : range(30)) fifo.writeNibble(data[i]);
    state = Run;
  }
}

auto CIC::cmdDie() -> void {
  debug(unusual, "[CIC::cmdDie] die command received by PIF");
  state = Dead;
}

auto CIC::cmdReset() -> void {
  debug(unimplemented, "[CIC::cmdReset]");
}
