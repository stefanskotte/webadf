-- wifirom OTA (Task 5): two firmware lines in one registry. Every release so far is the WiFiFloppy's (the default);
-- wifirom's main board releases are 'rom'. Version and sequence become unique PER LINE: each line counts its own
-- sequence (the signed manifest's anti-rollback number, which a board only compares with its own line's).
ALTER TABLE "firmware_releases" DROP CONSTRAINT "firmware_releases_version_key";--> statement-breakpoint
ALTER TABLE "firmware_releases" DROP CONSTRAINT "firmware_releases_sequence_key";--> statement-breakpoint
ALTER TABLE "firmware_releases" ADD COLUMN "product" text DEFAULT 'floppy' NOT NULL;--> statement-breakpoint
ALTER TABLE "firmware_releases" ADD CONSTRAINT "firmware_releases_product_version_key" UNIQUE("product","version");--> statement-breakpoint
ALTER TABLE "firmware_releases" ADD CONSTRAINT "firmware_releases_product_sequence_key" UNIQUE("product","sequence");--> statement-breakpoint
ALTER TABLE "firmware_releases" ADD CONSTRAINT "firmware_releases_product_check" CHECK ("firmware_releases"."product" in ('floppy', 'rom'));