| The tests' cartridge program: a red sprite, a green fix tile on a blue backdrop, the
| timer every 50 lines, a command to the Z80 and its answer kept in RAM.
        .text
        .org 0
        dc.l    0x0010F300, 0x00000122
        .org 0x64
        dc.l    vblank, timer
        .org 0x100
        .ascii  "NEO-GEO"
        dc.b    0
        dc.w    0x0999                  | NGH
        .org 0x122
        jmp     start
start:  move.w  #0x2700, %sr
        lea     0x0010F300, %sp
        move.w  #0x4F00, 0x00400022     | palette 1, colour 1: red
        move.w  #0x20F0, 0x00400042     | palette 2, colour 1: green
        move.w  #0x100F, 0x00401FFE     | backdrop: blue
        move.w  #1, 0x003C0004          | VRAM modulo 1
        move.w  #0x70A4, 0x003C0000     | fix: column 5, row 4
        move.w  #0x2001, 0x003C0002     | tile 1, palette 2
        move.w  #0x0040, 0x003C0000     | sprite 1's first tile
        move.w  #0x0002, 0x003C0002     | tile 2
        move.w  #0x0100, 0x003C0002     | palette 1
        move.w  #0x8001, 0x003C0000
        move.w  #0x0FFF, 0x003C0002     | full size
        move.w  #0x8201, 0x003C0000
        move.w  #0xD801, 0x003C0002     | line 80, one tile tall
        move.w  #0x8401, 0x003C0000
        move.w  #0x3200, 0x003C0002     | x 100
        move.w  #0x00B0, 0x003C0006     | timer: on, loaded when written, repeating
        move.w  #0, 0x003C0008
        move.w  #19199, 0x003C000A      | 50 lines of 384 pixels
        move.b  #0x42, 0x00320000       | a command for the Z80
        move.w  #0x2000, %sr
loop:   move.b  %d0, 0x00300001       | the watchdog, kicked
        move.b  0x00320000, %d0
        move.b  %d0, 0x00100000
        bra     loop
vblank: addq.l  #1, 0x00100010
        move.w  #4, 0x003C000C
        rte
timer:  addq.l  #1, 0x00100014
        move.w  #2, 0x003C000C
        rte
