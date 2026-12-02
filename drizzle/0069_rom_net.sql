-- romnet from the web app (2026-12-02): Board settings' ROM section switches romnet on or off, on adapter port A or B,
-- on a wifirom main board or a combined board; the poll carries it as "romNet":{seq,on,port} to a board that sends
-- ?romNetAck= (src/lib/rom/net.ts).
ALTER TABLE "devices" ADD COLUMN "rom_net" boolean DEFAULT false NOT NULL;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "rom_net_version" integer DEFAULT 0 NOT NULL;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "rom_net_port" text DEFAULT 'A' NOT NULL;