CREATE TABLE "rom_jobs" (
	"id" text PRIMARY KEY NOT NULL,
	"org_id" text NOT NULL,
	"device_id" text NOT NULL,
	"seq" integer NOT NULL,
	"kind" text NOT NULL,
	"args" jsonb NOT NULL,
	"state" text DEFAULT 'pending' NOT NULL,
	"error" text,
	"result" jsonb,
	"created_by" text,
	"created_at" timestamp with time zone DEFAULT now() NOT NULL,
	"sent_at" timestamp with time zone,
	"done_at" timestamp with time zone
);
--> statement-breakpoint
CREATE TABLE "roms" (
	"id" text PRIMARY KEY NOT NULL,
	"org_id" text NOT NULL,
	"sha256" text NOT NULL,
	"name" text NOT NULL,
	"detected_name" text,
	"kind" text NOT NULL,
	"ver" integer,
	"rev" integer,
	"size" integer NOT NULL,
	"bus" integer NOT NULL,
	"crc32" text NOT NULL,
	"source_name" text,
	"created_by" text,
	"created_at" timestamp with time zone DEFAULT now() NOT NULL
);
--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "kind" text DEFAULT 'floppy' NOT NULL;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "rom_state" jsonb;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "rom_state_at" timestamp with time zone;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "rom_job_version" integer DEFAULT 0 NOT NULL;--> statement-breakpoint
ALTER TABLE "rom_jobs" ADD CONSTRAINT "rom_jobs_device_id_devices_id_fk" FOREIGN KEY ("device_id") REFERENCES "public"."devices"("id") ON DELETE cascade ON UPDATE no action;--> statement-breakpoint
ALTER TABLE "roms" ADD CONSTRAINT "roms_sha256_blobs_sha256_fk" FOREIGN KEY ("sha256") REFERENCES "public"."blobs"("sha256") ON DELETE no action ON UPDATE no action;--> statement-breakpoint
CREATE UNIQUE INDEX "rom_jobs_device_seq_uniq" ON "rom_jobs" USING btree ("device_id","seq");--> statement-breakpoint
CREATE INDEX "rom_jobs_org_idx" ON "rom_jobs" USING btree ("org_id");--> statement-breakpoint
CREATE UNIQUE INDEX "roms_org_sha_uniq" ON "roms" USING btree ("org_id","sha256");--> statement-breakpoint
CREATE INDEX "roms_org_idx" ON "roms" USING btree ("org_id");--> statement-breakpoint
CREATE INDEX "roms_sha_idx" ON "roms" USING btree ("sha256");