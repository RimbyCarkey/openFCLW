.syntax unified
.thumb

.section .hook, "ax", %progbits
    bl route_right_wear

.section .text, "ax", %progbits
.thumb_func
route_right_wear:
    @ Keep the existing Rev 45 right-only shim for every other request.
    push {r0-r4, lr}
    cmp r0, #9
    bne prior
    cmp r2, #10
    blo prior
    cmp r2, #11
    bhi prior

    @ Setting write envelope and one- or two-byte protobuf message ID.
    ldrb r0, [r1]
    cmp r0, #0x08
    bne prior
    ldrb r0, [r1, #1]
    cmp r0, #0x01
    bne prior
    ldrb r0, [r1, #2]
    cmp r0, #0x10
    bne prior
    ldrb r0, [r1, #3]
    cmp r2, #11
    beq long_id
    cmp r0, #0x80
    bhs prior
    adds r4, r1, #4
    b body
long_id:
    cmp r0, #0x80
    blo prior
    ldrb r0, [r1, #4]
    cmp r0, #1
    bne prior
    adds r4, r1, #5
body:
    adr r2, wear_enable
    movs r3, #0
compare:
    ldrb r0, [r4, r3]
    ldrb ip, [r2, r3]
    cmp r0, ip
    bne prior
    adds r3, #1
    cmp r3, #6
    bne compare

    ldr r4, =0x00465d4d
    blx r4
    cmp r0, #1
    bne prior
    ldr r4, =0x004d429d
    blx r4
    cmp r0, #1
    bne prior
    pop.w {r0-r4, lr}
    movs r3, #0
    ldr ip, =0x00465f11
    bx ip
prior:
    pop.w {r0-r4, lr}
    ldr ip, =0x007def91
    bx ip

.balign 4
wear_enable:
    .byte 0x1a, 0x04, 0x2a, 0x02, 0x08, 0x01
.balign 4
.ltorg
