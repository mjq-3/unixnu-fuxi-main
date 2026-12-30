#!/usr/bin/env python3
"""Apply the vermeer-root-partition runtime selection patch to ShengUfs.

Ported from qusno1/ShengUfs commits bf217394 + 72d022f7 (vermeer fork):
  - NativeUfs.cpp: gRootPartitionName (default "userdata") in an anonymous namespace,
    and NativeUfs::startRoot reads the boot argument vermeer-root-partition into a static buffer.
  - RootLayout.h: use the runtime name for the GPT partition match instead of "userdata".
"""
import sys
from pathlib import Path

base = Path(sys.argv[1]) if len(sys.argv) > 1 else Path('device/drivers/ShengUfs')
nu = base / 'NativeUfs.cpp'
rl = base / 'RootLayout.h'

s = nu.read_text()
if 'gRootPartitionName' in s:
    print('ShengUfs already patched')
    sys.exit(0)

a1 = 'static void rootDiagnosticFailure (const char *reason);\n'
assert a1 in s, 'shengu anchor1 not found'
s = s.replace(a1, a1 + '\nnamespace {\nconst char *gRootPartitionName = "userdata";\n}\n', 1)

a2 = 'bool NativeUfs::startRoot (IOService *provider)\n{\n  const char *why = "";\n'
assert a2 in s, 'shengu anchor2 not found'
add = (
    '  {\n'
    '    static char partitionName[32];\n'
    '    char name[32] = {};\n'
    '    if (PE_parse_boot_argn ("vermeer-root-partition", name, sizeof (name)) && name[0]) {\n'
    '      for (unsigned i = 0; i < sizeof (partitionName); i++) partitionName[i] = name[i];\n'
    '      partitionName[sizeof (partitionName) - 1] = 0;\n'
    '      gRootPartitionName = partitionName;\n'
    '      IOLog ("NativeUfs: root partition is %s\\n", partitionName);\n'
    '    }\n'
    '  }\n'
)
s = s.replace(a2, a2 + add, 1)
nu.write_text(s)

r = rl.read_text()
b1 = 'struct RootWindow {'
assert b1 in r, 'rootlayout anchor1 not found'
r = r.replace(b1, 'extern const char *gRootPartitionName;\n\n' + b1, 1)

b2 = '  static const char wanted[] = "userdata";\n'
assert b2 in r, 'rootlayout anchor2 not found'
r = r.replace(
    b2,
    '  const char *wanted = gRootPartitionName;\n'
    '  size_t wantedLen = 0;\n'
    '  while (wanted[wantedLen] && wantedLen <= 31) wantedLen++;\n',
    1,
)

b3 = (
    '    bool match = true;\n'
    '    for (unsigned c = 0; c < sizeof (wanted); c++) {\n'
    '      if (entry[56 + 2 * c] != static_cast<uint8_t> (wanted[c]) || entry[57 + 2 * c] != 0) {\n'
    '        match = false;\n'
    '        break;\n'
    '      }\n'
    '    }\n'
)
assert b3 in r, 'rootlayout anchor3 not found'
b4 = (
    '    bool match = wantedLen > 0 && wantedLen <= 31;\n'
    '    for (unsigned c = 0; match && c < wantedLen; c++) {\n'
    '      if (entry[56 + 2 * c] != static_cast<uint8_t> (wanted[c]) || entry[57 + 2 * c] != 0) {\n'
    '        match = false;\n'
    '      }\n'
    '    }\n'
    '    if (match && entry[56 + 2 * wantedLen] != 0) {\n'
    '      match = false;\n'
    '    }\n'
)
r = r.replace(b3, b4, 1)
rl.write_text(r)
print('PATCHED ShengUfs: vermeer-root-partition runtime selection')
