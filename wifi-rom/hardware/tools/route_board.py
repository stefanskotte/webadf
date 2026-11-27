#!/usr/bin/env python3
"""Autoroute stages, run with KiCad's Python: route_board.py dsn|ses|pour <board.kicad_pcb> [session.ses]

dsn   mark In1 as a ground plane and export Specctra for Freerouting
ses   import a routed session
pour  add the ground and power pours, fill every zone, and save
"""
import os
import sys

sys.path.insert(0, '/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/lib/python3.9/site-packages')
import pcbnew

MM = pcbnew.FromMM


def add_zone(b, net, layer, inset=0.25, priority=0):
    box = b.GetBoardEdgesBoundingBox()
    x0, y0, x1, y1 = box.GetLeft(), box.GetTop(), box.GetRight(), box.GetBottom()
    z = pcbnew.ZONE(b)
    z.SetLayer(layer)
    z.SetNetCode(b.GetNetInfo().GetNetItem(net).GetNetCode())
    z.SetAssignedPriority(priority)
    z.SetMinThickness(MM(0.12))
    z.SetLocalClearance(MM(0.12))
    z.SetThermalReliefGap(MM(0.2))
    z.SetThermalReliefSpokeWidth(MM(0.25))
    z.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL)
    ol = z.Outline()
    ol.NewOutline()
    for x, y in ((x0, y0), (x1, y0), (x1, y1), (x0, y1)):
        ol.Append(x, y)
    b.Add(z)
    return z


def main():
    stage, path = sys.argv[1], sys.argv[2]
    b = pcbnew.LoadBoard(path)
    two = b.GetCopperLayerCount() == 2
    if stage == 'dsn':
        # Two-layer boards have no plane: ground is routed as ordinary tracks and poured afterwards.
        if not two:
            b.SetLayerType(pcbnew.In1_Cu, pcbnew.LT_POWER)
        if not two and not any(z.GetLayer() == pcbnew.In1_Cu for z in b.Zones()):
            add_zone(b, 'GND', pcbnew.In1_Cu)
        if len(sys.argv) > 3 and not any(z.GetIsRuleArea() for z in b.Zones()):
            # Temporary top-side keepout so the router stays off the regulator copper.
            x0, y0, x1, y1 = [MM(float(v)) for v in sys.argv[3].split(',')]
            k = pcbnew.ZONE(b)
            k.SetIsRuleArea(True)
            k.SetLayer(pcbnew.F_Cu)
            k.SetDoNotAllowTracks(True)
            k.SetDoNotAllowVias(True)
            k.SetDoNotAllowPads(False)
            k.SetDoNotAllowFootprints(False)
            k.SetDoNotAllowZoneFills(False)
            ol = k.Outline()
            ol.NewOutline()
            for x, y in ((x0, y0), (x1, y0), (x1, y1), (x0, y1)):
                ol.Append(x, y)
            b.Add(k)
        pcbnew.ExportSpecctraDSN(b, path.replace('.kicad_pcb', '.dsn'))
    elif stage == 'ses':
        if not pcbnew.ImportSpecctraSES(b, sys.argv[3]):
            raise SystemExit('SES import failed')
    elif stage == 'pour':
        for z in list(b.Zones()):
            if z.GetIsRuleArea():
                b.Remove(z)
        add_zone(b, 'GND', pcbnew.B_Cu)
        if two:
            add_zone(b, 'GND', pcbnew.F_Cu)
            # Two-layer boards use coarser rules (0.15 mm minimum connection), so the pours must not neck below it.
            for z in b.Zones():
                z.SetMinThickness(MM(0.2))
        else:
            add_zone(b, '+3V3', pcbnew.In2_Cu)
        filler = pcbnew.ZONE_FILLER(b)
        filler.Fill(b.Zones())
    else:
        raise SystemExit(__doc__)
    b.Save(path)
    print(stage, 'ok; tracks', len(b.GetTracks()), 'zones', len(list(b.Zones())))


if __name__ == '__main__':
    main()
