# e4_radio.py: rev E step 4, the LWB+'s lines by hand (45-degree legs, clearance-checked as placed).
# U1's south side, west -> east: GP21 CLK, GP22 CS, GP23 D, GP24 32K, GP25 ON (pins 21, 22, 23, 25, 26). The west three turn
# west under U1's corner (nested, y 127.65 / 127.95 / 128.25); 32K and ON drop between C13 and C14 and turn west above
# C25 (y 130.2 / 130.5). All five run down the corridor beside U5 (x 140.8 / 141.1 / 141.4 / 141.7 / 142.0), then:
#   ON  -> south-east to pad 12 (WL_REG_ON); a back-layer jumper under the module on to pad 21 (BT_REG_ON);
#   32K, D, CS, CLK -> the channel down the module's west side (x 141.25 / 139.89 / 139.4 / 139.1), each into its pad
#   (32K 19; D through R30 / R31 to pads 22 / 23 and on to 25 / 26; CS 27; CLK along the bottom edge into pad 29).
#   Pad 20 (VDD_VIO) and the GND pads take vias under the module (power and ground only, plus ON's jumper).
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from hr import *

b = Board()
VD = dict(d=0.5, h=0.3)
CLK, CS, D, K32, ON = '/MCU/WL_CLK', '/MCU/WL_CS', '/MCU/WL_D', '/MCU/WL_32K', '/MCU/WL_ON'
T(b, CLK, 'F.Cu', [(143.2, 126.95), (143.2, 127.35), (142.9, 127.65), (141.1, 127.65), (140.8, 127.95), (140.8, 137.3),
                   (139.1, 139.0), (139.1, 153.05), (139.5, 153.45), (143.78, 153.45), (144.18, 153.05), (144.18, 152.75)])
T(b, CS, 'F.Cu', [(143.6, 126.95), (143.6, 127.35), (143.0, 127.95), (141.4, 127.95), (141.1, 128.25), (141.1, 137.4),
                  (139.4, 139.1), (139.4, 151.45), (139.7, 151.75), (142.15, 151.75)])
T(b, D, 'F.Cu', [(144.0, 126.95), (144.0, 127.35), (143.1, 128.25), (141.7, 128.25), (141.4, 128.55), (141.4, 137.5),
                 (139.89, 139.01), (139.89, 150.45), (140.19, 150.75), (142.15, 150.75)])
T(b, D, 'F.Cu', [(139.89, 149.75), (142.15, 149.75)])
T(b, '/MCU/WL_DO', 'F.Cu', [(140.91, 146.75), (142.15, 146.75)])
T(b, '/MCU/WL_IRQ', 'F.Cu', [(140.91, 147.75), (142.15, 147.75)])
T(b, K32, 'F.Cu', [(144.8, 126.95), (144.8, 127.45), (144.4, 127.85), (144.4, 129.95), (144.15, 130.2), (142.0, 130.2),
                   (141.7, 130.5), (141.7, 137.6), (141.25, 138.05), (141.25, 143.45), (141.55, 143.75), (142.15, 143.75)])
T(b, ON, 'F.Cu', [(145.2, 126.95), (145.2, 127.6), (144.75, 128.05), (144.75, 130.25), (144.5, 130.5), (142.3, 130.5),
                  (142.0, 130.8), (142.0, 134.8), (145.18, 137.98), (145.18, 139.6)])
V(b, ON, (145.18, 139.6), **VD)
T(b, ON, 'B.Cu', [(145.18, 139.6), (145.18, 144.32), (143.75, 145.75), (143.1, 145.75)])
V(b, ON, (143.1, 145.75), **VD)
T(b, ON, 'F.Cu', [(143.1, 145.75), (142.15, 145.75)])
T(b, '+3.3V', 'F.Cu', [(142.15, 144.75), (143.1, 144.75)], w=0.2); V(b, '+3.3V', (143.1, 144.75), **VD)
# ground: vias inside the module by its GND pads and between the centre pads (the top pour joins them)
for pad, v in ((18, (143.1, 142.75)), (24, (143.1, 148.75)), (14, (143.18, 139.6)), (28, (143.18, 151.9)), (30, (145.18, 151.9)),
               (6, (151.18, 139.6)), (1, (156.18, 139.6))):
    p = b.pxy('M1', pad); T(b, 'GND', 'F.Cu', [p, v], w=0.2); V(b, 'GND', v, **VD)
for v in ((148.93, 145.76), (150.43, 145.76)): V(b, 'GND', v, **VD)
b.save(); print('e4 radio routed')
