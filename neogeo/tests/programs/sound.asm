; The tests' Z80 program: answers each command with the command plus one, and plays a
; square wave on the SSG's channel A. (z80asm's org does not pad: defs does.)
        org 0
        di
        jp start
        defs 56-$
        ei
        reti
        defs 102-$
        push af
        in a,(0)
        inc a
        out (12),a
        pop af
        retn
start:  ld sp,65535
        im 1
        ld a,0
        out (4),a
        ld a,64
        out (5),a
        ld a,1
        out (4),a
        ld a,0
        out (5),a
        ld a,7
        out (4),a
        ld a,62
        out (5),a
        ld a,8
        out (4),a
        ld a,15
        out (5),a
        out (8),a
loop:   jr loop
