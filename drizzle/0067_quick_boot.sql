-- Quick boot (spec 2026-12-01): the disk a board's flash slot should hold, the cursor, and what the board reports.
ALTER TABLE "devices" ADD COLUMN "quick_boot_sha256" text;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "quick_boot_disk_id" text;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "quick_boot_game_id" text;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "quick_boot_disk_no" integer;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "quick_boot_disk_version" integer;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "quick_boot_version" integer DEFAULT 0 NOT NULL;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "quick_boot_reported" text;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "quick_boot_on" boolean DEFAULT false NOT NULL;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "quick_boot_timing" text;