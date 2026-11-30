-- One Amiga, two boards (romnet spec phase 5, rule 2): the other board on the same Amiga, and which link serves it.
ALTER TABLE "devices" ADD COLUMN "same_amiga_as" text;--> statement-breakpoint
ALTER TABLE "devices" ADD COLUMN "link_prefer" text DEFAULT 'auto' NOT NULL;