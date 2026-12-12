# e2_u1.py: U1's pads take the re-ordered GPIOs (sch_gpio.py): 17 BUZZER, 20 ACT_LED, 21 WL_CLK, 22 WL_CS, 23 WL_D,
# 25 WL_32K, 26 WL_ON, 37 free. BUZZER's and ACT_LED's old stubs at pads 21/22 out; each joins its own back-layer
# run from the new pad (GP17 -> BUZZER's run at x 140.25, GP20 -> ACT_LED's at x 139.95), no crossing.
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from hr import *

b = Board()
NEW = {'17': 'BUZZER', '20': 'ACT_LED', '21': '/MCU/WL_CLK', '22': '/MCU/WL_CS', '23': '/MCU/WL_D', '25': '/MCU/WL_32K',
       '26': '/MCU/WL_ON', '37': ''}
for p in b.fps['U1'].Pads():
    if p.GetNumber() in NEW: p.SetNet(b.B.FindNet(NEW[p.GetNumber()]))
# BUZZER: was pad 21 -> via (142.548, 127.114) -> back west -> up x 140.25
b.rm('BUZZER', (143.2, 126.95), (143.036, 127.114), 'F.Cu'); b.rm('BUZZER', (143.036, 127.114), (142.548, 127.114), 'F.Cu')
b.rmvia('BUZZER', (142.548, 127.114)); b.rm('BUZZER', (142.548, 127.114), (140.55, 127.114), 'B.Cu')
b.rm('BUZZER', (140.55, 127.114), (140.25, 126.814), 'B.Cu'); b.rm('BUZZER', (140.25, 126.814), (140.25, 116.55), 'B.Cu')
# ACT_LED: was pad 22 -> via (142.1194, 127.6275) -> back west -> up x 139.95
b.rm('ACT_LED', (143.6, 127.3433), (143.3158, 127.6275), 'F.Cu'); b.rm('ACT_LED', (143.3158, 127.6275), (142.1194, 127.6275), 'F.Cu')
b.rmvia('ACT_LED', (142.1194, 127.6275)); b.rm('ACT_LED', (142.119, 127.627), (140.25, 127.627), 'B.Cu')
b.rm('ACT_LED', (140.25, 127.627), (139.95, 127.327), 'B.Cu'); b.rm('ACT_LED', (139.95, 127.327), (139.95, 121.75), 'B.Cu')
# BUZZER from GP17: top stub NW into a via in the column BUZZER and ACT_LED left free, back straight up to its run
T(b, 'BUZZER', 'F.Cu', [(142.05, 124.6), (141.475, 124.6), (140.325, 123.45), (140.25, 123.45)])
V(b, 'BUZZER', (140.25, 123.45), d=0.5, h=0.3)
T(b, 'BUZZER', 'B.Cu', [(140.25, 123.45), (140.25, 116.55)])
b.rm('ACT_LED', (139.95, 121.75), (139.536, 121.336), 'B.Cu')
# ACT_LED from GP20: top stub SW past OLED_SCL's via into a via south of it, back NW into the freed column and up
T(b, 'ACT_LED', 'F.Cu', [(142.05, 125.8), (141.7, 125.8), (141.15, 126.35), (140.7, 126.35)])
V(b, 'ACT_LED', (140.7, 126.35), d=0.5, h=0.3)
T(b, 'ACT_LED', 'B.Cu', [(140.7, 126.35), (139.75, 125.4), (139.75, 121.55), (139.536, 121.336)])
b.save(); print('e2 u1 placed')
