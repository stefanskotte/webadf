-- A copy back in parts (2026-12-02): POST /api/device/rom-upload?offset=&total=&sha256= stages a board's WROM container
-- part by part (<= 64 KB, idempotent per offset); the part that ends it commits it against its sha256 and records the
-- answer for a retry (src/app/api/device/rom-upload/route.ts). Whole-body uploads are unchanged.
CREATE TABLE "rom_upload_parts" (
	"device_id" text NOT NULL,
	"sha256" text NOT NULL,
	"offset" integer NOT NULL,
	"data" "bytea" NOT NULL,
	CONSTRAINT "rom_upload_parts_device_id_sha256_offset_pk" PRIMARY KEY("device_id","sha256","offset")
);
--> statement-breakpoint
CREATE TABLE "rom_upload_sessions" (
	"device_id" text NOT NULL,
	"sha256" text NOT NULL,
	"total" integer NOT NULL,
	"rom_id" text,
	"existed" boolean,
	"created_at" timestamp with time zone DEFAULT now() NOT NULL,
	CONSTRAINT "rom_upload_sessions_device_id_sha256_pk" PRIMARY KEY("device_id","sha256")
);
--> statement-breakpoint
ALTER TABLE "rom_upload_parts" ADD CONSTRAINT "rom_upload_parts_device_id_devices_id_fk" FOREIGN KEY ("device_id") REFERENCES "public"."devices"("id") ON DELETE cascade ON UPDATE no action;--> statement-breakpoint
ALTER TABLE "rom_upload_sessions" ADD CONSTRAINT "rom_upload_sessions_device_id_devices_id_fk" FOREIGN KEY ("device_id") REFERENCES "public"."devices"("id") ON DELETE cascade ON UPDATE no action;