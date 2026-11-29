| The tests' BIOS: not SNK's. It starts the 68000, says which BIOS vectors to use, and
| jumps to the cartridge's entry (the USER routine of its header, at 0x122) with the
| cartridge's vectors switched in.
        .text
        .org 0
        dc.l    0x0010F300, 0x00C00402
        .org 0x402
entry:  move.w  #0x2700, %sr
        lea     0x0010F300, %sp
        move.w  #7, 0x003C000C          | acknowledge every interrupt
        move.b  #1, 0x003A0013          | REG_SWPROM: the cartridge's vectors
        move.b  #1, 0x003A001B          | REG_CRTFIX: the cartridge's fix layer
        jmp     0x00000122
