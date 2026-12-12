# newnets.py: the nets rev D adds (ROM link) plus RUN, which is routed again to TP1's new place
NEW = set()
for p in ('A', 'B'):
    NEW |= {'%s_%s' % (s, p) for s in ('SWDIO', 'SWCLK', 'READY', 'nCS', 'MISO', 'MOSI', 'SCK', 'RUN', 'VSENSE', '+5V')}
    NEW |= {'%s_%s_MCU' % (s, p) for s in ('SWDIO', 'SWCLK', 'READY', 'nCS', 'MISO', 'MOSI', 'SCK')}
NEW |= {'AMIGA_nRST', 'RST_DRV', 'RST_SENSE'}
