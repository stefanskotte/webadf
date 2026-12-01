-- Quick boot (spec 2026-12-01): the disk a board's flash slot should hold (its game and number are read from disks),
-- the cursor, what the board reports, and the slot sha DF0 was loaded with at this power-on (the read-only lock).
ALTER TABLE "devices" ADD COLUMN "quick_boot_sha256" text;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "quick_boot_disk_id" text;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "quick_boot_disk_version" integer;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "quick_boot_version" integer DEFAULT 0 NOT NULL;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "quick_boot_reported" text;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "quick_boot_on" boolean DEFAULT false NOT NULL;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "quick_boot_timing" text;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "quick_boot_boot_sha256" text;