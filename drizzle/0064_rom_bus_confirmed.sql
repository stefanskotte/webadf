ALTER TABLE "roms" ADD COLUMN "bus_confirmed" boolean DEFAULT false NOT NULL;--> statement-breakpoint
-- Backfill (generated from src/lib/rom/known-roms.ts): a ROM whose crc32 is an official Kickstart has a certain bus.
-- Every other ROM keeps its guessed bus, unconfirmed, until the user says which Amiga it is for (ROM: in Files).
UPDATE "roms" SET "bus" = 32, "bus_confirmed" = true WHERE "crc32" IN (
  '0078f607', '1483a091', '1b84cb33', '1e62d4a5', '234a7233', '2b4566f1', '2b653371', '36bbcd8a',
  '3ac99edc', '43b6dd22', '46335b57', '4bea9798', '50c3529c', '588a5e6d', '5c40328a', '6c9b07d2',
  '74c0b23f', '75932c3a', '75a2b2a5', '9188a509', '9bb8fc93', '9e6ac152', 'af3452ec', 'b18d3b67',
  'b6a4698e', 'b87506a7', 'ba35f8eb', 'bc0ec13f', 'bd1ff75e', 'd47e18fd', 'd6bae334', 'd6d0ef3e',
  'e0f37258', 'efb239cc', 'f17fa97f', 'f3af46cc', 'f3ced3b8'
);--> statement-breakpoint
UPDATE "roms" SET "bus" = 16, "bus_confirmed" = true WHERE "crc32" IN (
  '261339f8', '299790ff', '43b0df7b', '4f078456', '568f8786', '64466c2a', '8173d7b6', '83028fb5',
  '8484f426', '9ed783d0', 'a6ce1636', 'c3bdb240', 'c4f0f55f', 'd060572a', 'd52b52fd', 'e1f50b0b',
  'e4458462', 'ec86dae2', 'fc24ae0d'
);
