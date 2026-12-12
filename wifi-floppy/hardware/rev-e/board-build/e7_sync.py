# e7_sync.py <netlist>: every pad's net as the schematic gives it (the unused module pads' and U1 GP29's "unconnected-"
# nets included); refuses to change a pad that has copper on another net.
import sys, os, re
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from lib import *
b = Board(); B = b.B
s = open(sys.argv[1]).read().split('(nets', 1)[1]
want = {}
for n in re.split(r'\n\t\t\(net\n', s)[1:]:
    name = re.search(r'\(name "([^"]*)"\)', n).group(1)
    for nd in re.findall(r'\(node(.*?)\n\t\t\t\)', n, re.S):
        want[(re.search(r'\(ref "([^"]+)"\)', nd).group(1), re.search(r'\(pin "([^"]+)"\)', nd).group(1))] = name
k = 0
for f in B.Footprints():
    for p in f.Pads():
        key = (f.GetReference(), p.GetNumber())
        if key not in want or p.GetNetname() == want[key]: continue
        assert p.GetNetname() == '' or p.GetNetname().startswith('unconnected-') or want[key].startswith('unconnected-'), (key, p.GetNetname(), want[key])
        n = B.FindNet(want[key])
        if n is None: n = pcbnew.NETINFO_ITEM(B, want[key]); B.Add(n); b.keep.append(n)
        p.SetNet(n); k += 1
b.save(); print('e7 synced', k, 'pads')
