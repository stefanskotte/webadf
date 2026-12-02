-- Combined board (spec 2026-12-02 §6): a third firmware line, 'combo' (the floppy firmware built with the ROM host,
-- tag combo-X.Y.Z). devices.kind is plain text with no check: 'combo' needs no schema change there.
ALTER TABLE "firmware_releases" DROP CONSTRAINT "firmware_releases_product_check";--> statement-breakpoint
ALTER TABLE "firmware_releases" ADD CONSTRAINT "firmware_releases_product_check" CHECK ("firmware_releases"."product" in ('floppy', 'rom', 'combo'));--> statement-breakpoint
-- The WiFiFloppy's and the combined board's lines count ONE sequence (src/lib/firmware-product.ts sequenceSpace): one
-- board moves between them and keeps one installed sequence, refusing any offer at or below it. Today's rows are all
-- 'floppy' (unique per product already), so the index builds on the registry as it is.
CREATE UNIQUE INDEX "firmware_releases_board_sequence_key" ON "firmware_releases" USING btree ("sequence") WHERE "firmware_releases"."product" in ('floppy', 'combo');
