# Agent 01 host SIMULATED vector run

exe: C:\Windows\TEMP\t05_indep\a05_t01_harness.exe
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
TV-FRAME-021     PASS  
TV-FRAME-022     PASS  
TV-FRAME-023     PASS  
TV-FRAME-024     PASS  

## Notes
- TV-FRAME-016: ADR-0005 J1 sanctioned runner mapping — model asserts transport-ring view (buffer_overflow=0); product counts 1 overflow episode per UART v1.2 §6.2.
- TV-FRAME-024: first-feed length_errors=37 (reference 37)
