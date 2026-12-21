
auto CIC::serialize(serializer& s) -> void {
  s(fifo.bits);
  s(seed);
  s(checksum);
  s(type);
  s(region);
  n1 reserved = 0;
  s(reserved);
  s(state);
}
