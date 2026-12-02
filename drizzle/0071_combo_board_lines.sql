-- One firmware line per combined board (2026-12-02): 'combo' the rev B trial (PIM726), 'combo-revd' rev D, both in the
-- floppy's sequence space; devices.board is what a combined board reports ("board":"pim726"|"revd") and picks its line
-- (src/lib/firmware-product.ts productOfDevice, deviceProductSql).
ALTER TABLE "firmware_releases" DROP CONSTRAINT "firmware_releases_product_check";--> statement-breakpoint
DROP INDEX "firmware_releases_board_sequence_key";--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "board" text;--> statement-breakpoint
CREATE UNIQUE INDEX "firmware_releases_board_sequence_key" ON "firmware_releases" USING btree ("sequence") WHERE "firmware_releases"."product" in ('floppy', 'combo', 'combo-revd');--> statement-breakpoint
ALTER TABLE "firmware_releases" ADD CONSTRAINT "firmware_releases_product_check" CHECK ("firmware_releases"."product" in ('floppy', 'rom', 'combo', 'combo-revd'));