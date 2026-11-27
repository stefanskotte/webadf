#!/usr/bin/env python3
"""Writes the two wifirom-specific footprints into hardware/lib/wifirom.pretty."""
import os
OUT = os.path.join(os.path.dirname(__file__), '..', 'lib', 'wifirom.pretty')

def socket():
    pads = []
    for n in range(1, 43):
        col = n <= 21
        row = n - 1 if col else 42 - n
        x, y = (-7.62 if col else 7.62), round(-25.4 + row * 2.54, 2)
        shape = 'rect' if n == 1 else 'circle'
        pads.append(f'(pad "{n}" thru_hole {shape} (at {x} {y}) (size 1.5 1.5) (drill 1.0) (layers "*.Cu" "*.Mask"))')
    # Narrow pads keep the board at 17.2 mm: pad edge 8.37 mm from centre, board edge 8.6 mm.
    body = '\n'.join(pads)
    return f'''(footprint "ROM_Socket_42_W15.24mm"
 (version 20241229) (generator "wifirom_gen") (layer "F.Cu")
 (descr "42-position Kickstart ROM socket pins. Pins 2-41 line up with a 40-pin socket; 1 and 42 then overhang.")
 (attr through_hole)
 (property "Reference" "J1" (at 0 -28 0) (layer "F.Fab") (effects (font (size 1 1) (thickness 0.15))))
 (property "Value" "ROM_SOCKET_42" (at 0 28 0) (layer "F.Fab") (effects (font (size 1 1) (thickness 0.15))))
 (fp_line (start -6.6 -26.4) (end -5.6 -26.4) (stroke (width 0.15) (type solid)) (layer "F.SilkS"))
 (fp_text user "1" (at -6.1 -25.4 0) (layer "F.SilkS") (effects (font (size 0.8 0.8) (thickness 0.12))))
 (fp_rect (start -8.6 -26.67) (end -6.7 26.67) (stroke (width 0.05) (type solid)) (fill no) (layer "F.CrtYd"))
 (fp_rect (start 6.7 -26.67) (end 8.6 26.67) (stroke (width 0.05) (type solid)) (fill no) (layer "F.CrtYd"))
 {body}
)
'''

def afc01():
    # Pad geometry from LCSC/EasyEDA's own package FPC-SMD_AFC01-S14FCA-00 (C262663).
    pads = [f'(pad "{n}" smd rect (at {round(-3.25 + (n - 1) * 0.5, 3)} -1.34) (size 0.3 1.3) (layers "F.Cu" "F.Paste" "F.Mask"))'
            for n in range(1, 15)]
    pads += [f'(pad "MP" smd rect (at {x} 1.34) (size 2.0 1.6) (layers "F.Cu" "F.Paste" "F.Mask"))' for x in (-4.948, 4.948)]
    body = '\n'.join(pads)
    return f'''(footprint "AFC01-S14FCA-00"
 (version 20241229) (generator "wifirom_gen") (layer "F.Cu")
 (descr "Jushuo AFC01-S14FCA-00 14P 0.5 mm FFC connector. Cable enters from +Y.")
 (attr smd)
 (property "Reference" "J2" (at 0 -3 0) (layer "F.Fab") (effects (font (size 1 1) (thickness 0.15))))
 (property "Value" "AFC01-S14FCA-00" (at 0 6 0) (layer "F.Fab") (effects (font (size 1 1) (thickness 0.15))))
 (fp_line (start -5.75 -0.5) (end -5.75 4.3) (stroke (width 0.1) (type solid)) (layer "F.Fab"))
 (fp_line (start 5.75 -0.5) (end 5.75 4.3) (stroke (width 0.1) (type solid)) (layer "F.Fab"))
 (fp_line (start -5.75 4.3) (end 5.75 4.3) (stroke (width 0.1) (type solid)) (layer "F.Fab"))
 (fp_line (start -6.1 -2.2) (end 6.1 -2.2) (stroke (width 0.05) (type solid)) (layer "F.CrtYd"))
 (fp_line (start 6.1 -2.2) (end 6.1 4.4) (stroke (width 0.05) (type solid)) (layer "F.CrtYd"))
 (fp_line (start 6.1 4.4) (end -6.1 4.4) (stroke (width 0.05) (type solid)) (layer "F.CrtYd"))
 (fp_line (start -6.1 4.4) (end -6.1 -2.2) (stroke (width 0.05) (type solid)) (layer "F.CrtYd"))
 {body}
)
'''
for name, text in (('ROM_Socket_42_W15.24mm', socket()), ('AFC01-S14FCA-00', afc01())):
    open(os.path.join(OUT, name + '.kicad_mod'), 'w').write(text)
