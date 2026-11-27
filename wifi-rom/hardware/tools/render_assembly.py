#!/usr/bin/env python3
"""Builds a render-only KiCad scene: the main board with two ROM adapters cabled to it.
Run with KiCad's Python: render_assembly.py <hardware dir> <scratch dir>, then render scene.kicad_pcb
(C='--quality high --background opaque'):
    kicad-cli pcb render scene.kicad_pcb -o assembly-iso.png -w 2400 -h 1500 $C --floor --perspective \
        --rotate '-55,0,-25' --zoom 1.4
    kicad-cli pcb render scene.kicad_pcb -o assembly-rear.png -w 2400 -h 1500 $C --floor --perspective \
        --rotate '-55,0,155' --zoom 1.4
    kicad-cli pcb render scene.kicad_pcb -o assembly-top.png -w 2400 -h 1300 $C --side top --zoom 1.5
    kicad-cli pcb render scene.kicad_pcb -o assembly-bottom.png -w 2400 -h 1300 $C --side bottom --zoom 1.5
The real boards are only read. The cables, the FFC connectors, the ROM pins and the RP2350B body are
simple generated VRML models; the passives, crystal and flash use KiCad's stock models.
"""
import os
import sys

sys.path.insert(0, '/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/lib/python3.9/site-packages')
import pcbnew

HW, OUT = sys.argv[1], sys.argv[2]
MM = pcbnew.FromMM
STOCK3D = '${KICAD10_3DMODEL_DIR}'
CABLE_LEN = 40.0           # free length of each FFC between the connector mouths
MAIN_J = {'A': (108.3, 87.3), 'B': (108.3, 112.0)}
AD_J2 = (100.0, 149.3)     # adapter FFC connector, opening faces +y (the board edge)

# Stock models for the adapter's generated footprints (scene only; the real boards are untouched).
MODELS = {
    'generic_capc1005x50': 'Capacitor_SMD.3dshapes/C_0402_1005Metric.step',
    'generic_capc1005x50_wide': 'Capacitor_SMD.3dshapes/C_0402_1005Metric.step',
    'generic_resc1005x35': 'Resistor_SMD.3dshapes/R_0402_1005Metric.step',
    'generic_soic127p790x195-8': 'Package_SO.3dshapes/SOIC-8_5.3x5.3mm_P1.27mm.step',
    'generic_xtalcc320x250x80-4': 'Crystal.3dshapes/Crystal_SMD_3225-4Pin_3.2x2.5mm.step',
}


def V(x, y):
    return pcbnew.VECTOR2I(MM(x), MM(y))


# ---------- VRML (KiCad reads 1 unit = 0.1 inch; VRML y is up, so screen y is negated) ----------
def box(x0, y0, z0, x1, y1, z1, rgb, shine=0.3, transp=0.0):
    u = 1 / 2.54
    cx, cy, cz = (x0 + x1) / 2 * u, -(y0 + y1) / 2 * u, (z0 + z1) / 2 * u
    sx, sy, sz = abs(x1 - x0) * u, abs(y1 - y0) * u, abs(z1 - z0) * u
    r, g, b = rgb
    return (f'Transform {{ translation {cx:.4f} {cy:.4f} {cz:.4f} children Shape {{ '
            f'appearance Appearance {{ material Material {{ diffuseColor {r} {g} {b} specularColor {shine} {shine} {shine} '
            f'shininess {shine} transparency {transp} }} }} geometry Box {{ size {sx:.4f} {sy:.4f} {sz:.4f} }} }} }}\n')


def write_wrl(name, shapes):
    path = os.path.join(OUT, name + '.wrl')
    with open(path, 'w') as f:
        f.write('#VRML V2.0 utf8\n' + ''.join(shapes))
    return path


BLACK, BROWN, GOLD = (0.08, 0.08, 0.08), (0.30, 0.18, 0.08), (0.85, 0.68, 0.25)
IVORY, BLUE, TIN = (0.92, 0.90, 0.82), (0.10, 0.30, 0.75), (0.75, 0.75, 0.75)


def ffc_connector():
    """AFC01-S14FCA-00 in footprint coordinates: body x +-5.75, y -0.5..4.3, mouth at +y."""
    s = [box(-5.75, -0.5, 0, 5.75, 3.0, 2.0, BLACK),
         box(-5.4, 3.0, 0.2, 5.4, 4.3, 2.1, BROWN),           # flip-lock actuator
         box(-6.0, 0.6, 0, -4.0, 2.1, 1.2, TIN), box(4.0, 0.6, 0, 6.0, 2.1, 1.2, TIN)]
    for i in range(14):
        x = -3.25 + 0.5 * i
        s.append(box(x - 0.1, -1.9, 0, x + 0.1, -0.5, 0.25, TIN))
    return write_wrl('ffc_connector', s)


def ffc_cable(length):
    """Flat cable along +x from 0 to length, centred on y=0, with blue stiffeners at both ends."""
    w, z0, z1 = 8.0, 0.85, 0.95
    s = [box(0, -w / 2, z0, length, w / 2, z1, IVORY, 0.1)]
    for x0, x1 in ((0, 5.5), (length - 5.5, length)):
        s.append(box(x0, -w / 2, z1, x1, w / 2, z1 + 0.15, BLUE, 0.2))
    for i in range(14):                                          # conductors seen through the insulation
        y = -3.25 + 0.5 * i
        s.append(box(5.5, y - 0.1, z1, length - 5.5, y + 0.1, z1 + 0.01, (0.80, 0.78, 0.70), 0.1))
    return write_wrl('ffc_cable', s)


def rom_pins():
    """Turned pins down from the 42-pin footprint into the Kickstart socket, plus a carrier strip per row."""
    s = []
    for x in (-7.62, 7.62):
        s.append(box(x - 1.25, -26.7, -1.6 - 2.2, x + 1.25, 26.7, -1.6, BLACK))
        for i in range(21):
            y = -25.4 + 2.54 * i
            s.append(box(x - 0.25, y - 0.25, -1.6 - 5.5, x + 0.25, y + 0.25, -1.6 - 2.2, GOLD, 0.6))
    return write_wrl('rom_pins', s)


def qfn80():
    s = [box(-5, -5, 0, 5, 5, 0.85, (0.12, 0.12, 0.12), 0.2),
         box(-4.2, -4.2, 0.85, -3.6, -3.6, 0.86, (0.4, 0.4, 0.4))]   # pin-1 dimple (rotated with U1)
    return write_wrl('qfn80', s)


# ---------- board merge ----------
def clone(item):
    try:
        c = item.Duplicate(False)
    except TypeError:
        c = item.Duplicate()
    return c.Cast() if hasattr(c, 'Cast') else c


def add_model(fp, path, offset=(0, 0, 0)):
    m = pcbnew.FP_3DMODEL()
    m.m_Filename = path
    m.m_Offset = pcbnew.VECTOR3D(*offset)
    fp.Models().push_back(m)


def model_fp(scene, ref, x, y, rot, path):
    fp = pcbnew.FOOTPRINT(scene)
    fp.SetReference(ref)
    fp.Reference().SetVisible(False)
    fp.Value().SetVisible(False)
    add_model(fp, path)
    fp.SetPosition(V(x, y))
    fp.SetOrientationDegrees(rot)
    scene.Add(fp)
    return fp


def main():
    scene = pcbnew.LoadBoard(os.path.join(HW, 'main-board', 'main-board.kicad_pcb'))
    scene.SetCopperLayerCount(4)
    conn = ffc_connector()
    cable = ffc_cable(CABLE_LEN + 2 * 2.0)     # 2 mm of each end sits inside the connector
    pins, qfn = rom_pins(), qfn80()

    for fp in scene.GetFootprints():
        if fp.GetReference() in ('J1', 'J2'):
            add_model(fp, conn)

    adapter = pcbnew.LoadBoard(os.path.join(HW, 'rom-adapter', 'rom-adapter.kicad_pcb'))
    angle = pcbnew.EDA_ANGLE(90, pcbnew.DEGREES_T)      # adapter's connector edge now faces the main board
    for port, (mx, my) in MAIN_J.items():
        # Main connector mouth is 4.3 mm left of its origin; the adapter's mouth is 4.3 mm right of its origin.
        ax = mx - 4.3 - CABLE_LEN - 4.3
        dx, dy = ax - AD_J2[0], my - AD_J2[1]
        nets = {}

        def remap(item):
            if not isinstance(item, pcbnew.BOARD_CONNECTED_ITEM) or item.GetNetCode() <= 0:
                return
            name = f'{port}/{item.GetNetname()}'
            if name not in nets:
                ni = pcbnew.NETINFO_ITEM(scene, name)
                scene.Add(ni)
                nets[name] = ni
            item.SetNet(nets[name])

        def place(c):
            c.Rotate(V(*AD_J2), angle)
            c.Move(V(dx, dy))
            scene.Add(c)

        for fp in adapter.GetFootprints():
            c = clone(fp)
            c.SetReference(f'{port}{fp.GetReference()}')
            for pad in c.Pads():
                remap(pad)
            name = fp.GetFPID().GetLibItemName().wx_str()
            if name in MODELS:
                c.Models().clear()
                add_model(c, f'{STOCK3D}/{MODELS[name]}')
            elif name == 'rpi_rp2350b_vias':
                c.Models().clear()
                add_model(c, qfn)
            elif name == 'AFC01-S14FCA-00':
                add_model(c, conn)
            elif name == 'ROM_Socket_42_W15.24mm':
                add_model(c, pins)
            place(c)
        for t in adapter.GetTracks():
            c = clone(t)
            remap(c)
            place(c)
        for d in adapter.GetDrawings():
            place(clone(d))
        for z in adapter.Zones():
            c = clone(z)
            remap(c)
            place(c)

        # Cable: from inside the adapter connector to inside the main-board connector.
        model_fp(scene, f'CABLE_{port}', ax + 4.3 - 2.0, my, 0, cable)

    pcbnew.ZONE_FILLER(scene).Fill(scene.Zones())
    out = os.path.join(OUT, 'scene.kicad_pcb')
    scene.Save(out)
    print('saved', out)


if __name__ == '__main__':
    main()
