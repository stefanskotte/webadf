// A device row's firmware line in SQL: firmware-product.ts productOfDevice, for the joins that compare it with
// firmware_releases.product (the offer, the download, the admin pages). Server only.
import { sql, type SQL } from 'drizzle-orm';
import { devices } from '@/db/schema/devices';

/** 'combo-revd' for a combined board that reported rev D, else its kind ('floppy' | 'rom' | 'combo'). */
export function deviceProductSql(): SQL<string> {
  return sql<string>`(case when ${devices.kind} = 'combo' and ${devices.board} = 'revd' then 'combo-revd'
    when ${devices.kind} in ('rom', 'combo') then ${devices.kind} else 'floppy' end)`;
}
