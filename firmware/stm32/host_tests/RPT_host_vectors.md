# Agent 01 host SIMULATED vector run

exe: harness.exe
total=32 PASS=32 FAIL=0

TV-CRC-001       PASS  C impl 0x4B37, selftest=0 (check value 0x4B37)
TV-CRC-002       PASS  empty -> 0xFFFF
TV-CRC-003       PASS  0x00 -> 0x40BF
TV-CRC-004       PASS  0x01 -> 0x807E
TV-CRC-005       PASS  scope: version..payload=0x208B, +SOF=0x45AF, +CRC=0x0000
TV-CRC-006       PASS  LSB first on wire
TV-CRC-007       PASS  LCG512=0x4C49 (C table==bitwise asserted in boot selftest=0)
TV-CRC-008       PASS  523-byte max frame, CRC literal 0xC64B matched
TV-FRAME-001     PASS  
TV-FRAME-002     PASS  
TV-FRAME-003     PASS  
TV-FRAME-004     PASS  
TV-FRAME-005     PASS  
TV-FRAME-006     PASS  
TV-FRAME-007     PASS  
TV-FRAME-008     PASS  
TV-FRAME-009     PASS  
TV-FRAME-010     PASS  
TV-FRAME-011     PASS  
TV-FRAME-012     PASS  
TV-FRAME-013     PASS  
TV-FRAME-014     PASS  
TV-FRAME-015     PASS  
TV-FRAME-016     PASS  
TV-FRAME-017     PASS  
TV-FRAME-018     PASS  
TV-FRAME-019     PASS  
TV-FRAME-020     PASS  
TV-FRAME-021e    PASS  
TV-FRAME-022e    PASS  
TV-FRAME-023e    PASS  
TV-FRAME-024e    PASS  length_errors after flood = 37 (reference ~37)

## Notes
- TV-FRAME-016: documented attribution difference — simulator model expects counters.buffer_overflow=0 (transport-ring model); product implementation counts 1 episode per v1.2 section 6.2.
