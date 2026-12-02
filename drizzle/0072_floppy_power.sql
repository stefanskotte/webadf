-- Rev D's floppy power (2026-12-02): the status's "floppy":{"power":bool}, false when the board runs from the ROM
-- socket's 5 V with the floppy power header dead; null on every board without the sense. Shown on the card.
ALTER TABLE "devices" ADD COLUMN "floppy_power" boolean;