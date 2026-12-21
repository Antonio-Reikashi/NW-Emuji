from pathlib import Path
import sys

source, output = map(Path, sys.argv[1:])
data = source.read_bytes()
if not data.startswith(b'MTLB'):
    raise ValueError(f'Unexpected Metal library: {source}')
with output.open('w') as stream:
    stream.write(f'static const uint8_t {source.stem}_metallib[] = {{\n')
    for offset in range(0, len(data), 16):
        stream.write('  ' + ', '.join(f'0x{x:02x}' for x in data[offset:offset+16]) + ',\n')
    stream.write('};\n')
