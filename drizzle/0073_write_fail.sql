-- Disk writes the board lost (2026-12-20): the status report's "writeFail":{"n","track","why"}, sent each time the
-- count moves (src/lib/write-fail.ts). NULL = none reported. Shown in the card's "Needs attention" strip for a week.
ALTER TABLE "devices" ADD COLUMN "write_fail_count" integer;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "write_fail_track" integer;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "write_fail_why" text;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "write_fail_at" timestamp with time zone;