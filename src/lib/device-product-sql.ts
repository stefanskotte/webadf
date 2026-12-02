// A device row's firmware line in SQL: firmware-product.ts productOfDevice, for the joins that compare it with
// firmware_releases.product (the offer, the download, the admin pages). Server only.
import { sql, type SQL } from 'drizzle-orm';
import { devices } from '@/db/schema/devices';

/** 'combo-revd' for a combined board that reported rev D, else its kind ('floppy' | 'rom' | 'combo'). */
export function deviceProductSql(): SQL<string> {
  return sql<string>`(case when ${devices.kind} = 'combo' and ${devices.board} = 'revd' then 'combo-revd'
    when ${devices.kind} in ('rom', 'combo') then ${devices.kind} else 'floppy' end)`;
}

/**
 * The line a board may be offered (firmware-product.ts offerProductOfDevice): as deviceProductSql, but NULL for a
 * combined board that has not reported its board ('pim726' | 'revd'), so it matches no release -- no offer, no download.
 */
export function deviceOfferProductSql(): SQL<string | null> {
  return sql<string | null>`(case when ${devices.kind} = 'combo' then (case ${devices.board} when 'revd' then 'combo-revd'
    when 'pim726' then 'combo' else null end) when ${devices.kind} = 'rom' then 'rom' else 'floppy' end)`;
}
