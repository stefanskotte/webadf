# e5_headers.py: rev E step 5, the J1/J5 swap's four lines (e1 moved the headers: J1 FROM MB now outside at x 95.25,
# J5 EXT DRV inside at x 106; the 30 pass-through pins kept their copper). Each new run crosses a header between its
# pin rows, as the pass-throughs do.
#  - SEL0_B: J1.10 joins its row-gap run at y 118.42; that run now continues east past J5 to R8's old diagonal.
#  - DRV_SEL_B: its back run at y 118.39 on east to J5.10.
#  - SEL1_B: J1.12 east along the row gap y 120.96, a via past J5, then rev D's own diagonal to R7 / U2.
#  - DRV_DET_B: from R37's run (x 93.6) east along y 113.34 and up beside J5 into J5.1; from the back run's end a via and
#    east along y 146.36 into J5.33.
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from hr import *
b = Board()
VD = dict(d=0.5, h=0.3)
T(b, 'SEL0_B', 'F.Cu', [(97.79, 117.15), (99.06, 118.42)])
b.rm('SEL0_B', (109.0, 117.15), (115.85, 124.0), 'F.Cu')
T(b, 'SEL0_B', 'F.Cu', [(107.27, 118.42), (110.27, 118.42)])
b.add_track([(110.27, 118.42), (115.85, 124.0)], 'SEL0_B', 'F.Cu', 0.15)   # rev D's own diagonal, unchanged past the split
b.rm('DRV_SEL_B', (96.55, 130.0625), (96.55, 118.39), 'B.Cu')
T(b, 'DRV_SEL_B', 'B.Cu', [(96.55, 130.0625), (96.55, 118.69), (96.85, 118.39), (107.3, 118.39), (108.54, 117.15)])
T(b, 'SEL1_B', 'F.Cu', [(97.79, 119.69), (99.06, 120.96), (109.81, 120.96)])
V(b, 'SEL1_B', (109.81, 120.96), **VD)
T(b, 'SEL1_B', 'B.Cu', [(109.81, 120.96), (114.2949, 125.4449)])
T(b, 'DRV_DET_B', 'F.Cu', [(93.6, 113.34), (104.43, 113.34), (104.73, 113.04), (104.73, 108.26), (106.0, 106.99)])
V(b, 'DRV_DET_B', (93.6, 145.98), **VD)
T(b, 'DRV_DET_B', 'F.Cu', [(93.6, 145.98), (93.98, 146.36), (104.73, 146.36), (106.0, 147.63)])
b.save(); print('e5 headers routed')
