// Writes src/lib/rom/menu-font8.ts from the adapter's menu_font8.h (the web's boot menu preview draws with it).
import { readFileSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { font8Module, MENU_FONT8_HEADER, MENU_FONT8_TS } from '@/lib/rom/menu-font8-gen';

writeFileSync(join(process.cwd(), MENU_FONT8_TS), font8Module(readFileSync(join(process.cwd(), MENU_FONT8_HEADER), 'utf8')));
console.log(`wrote ${MENU_FONT8_TS}`);
