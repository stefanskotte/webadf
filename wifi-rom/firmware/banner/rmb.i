| The mouse buttons of port 0. The right one, for the 68000 programs the adapter serves (menu.S's banner mode; the start-up check reads it
| the same way). It is not a CIA bit like the left one: it sits on Paula's pot pin DATLY. RMB_SETUP makes the pot
| pins outputs driven high (POTGO $FF00); a pressed button pulls DATLY low, so POTINP bit 10 reads 0. The pin needs a
| moment to settle after the POTGO write: read it later, not right after (peek.S waits ~1 ms, and reads twice). a6 = $DFF000.
.macro RMB_SETUP
    move.w  #0xff00,0x34(%a6)       | POTGO
.endm

| Z set (beq) when the right button is down. Changes nothing but the flags.
.macro RMB_DOWN
    btst    #2,0x16(%a6)            | POTINP bit 10: bit 2 of its high byte (DATLY)
.endm

| The left mouse button of port 0 (its fire line): CIA-A PRA bit 6, 0 when pressed (an input from the reset: DDRA is
| 0 until Kickstart sets it). Z set (beq) when it is down; changes nothing but the flags. The start-up check reads it
| with the right button's settle and two reads.
.macro LMB_DOWN
    btst    #6,0xbfe001             | CIA-A PRA: /FIR0
.endm
