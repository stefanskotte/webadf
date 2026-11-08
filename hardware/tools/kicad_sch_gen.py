"""Tiny label-based KiCad schematic writer shared by the wifirom board generators.

Every symbol is placed on a grid and each pin gets a short label at its connection
point, so connectivity is a plain table in the generator and easy to review.
Symbols come from KiCad's own libraries and are embedded the way KiCad embeds them.
"""
import math
import re
import uuid

KICAD_SYMBOLS = '/Applications/KiCad/KiCad.app/Contents/SharedSupport/symbols'
NS = uuid.UUID('6f1c1a52-6d4f-4d3a-9d2e-1b2f8a7c0a11')


def uid(*parts):
    """Stable UUIDs, so regenerating a schematic does not churn the PCB's links to it."""
    return str(uuid.uuid5(NS, '/'.join(str(p) for p in parts)))


def _block(text, start):
    depth, j, in_str = 0, start, False
    while True:
        c = text[j]
        if in_str:
            if c == '\\':
                j += 1
            elif c == '"':
                in_str = False
        elif c == '"':
            in_str = True
        elif c == '(':
            depth += 1
        elif c == ')':
            depth -= 1
            if depth == 0:
                return text[start:j + 1]
        j += 1


_lib_cache = {}


def _lib(name):
    if name not in _lib_cache:
        with open(f'{KICAD_SYMBOLS}/{name}.kicad_sym', encoding='utf-8') as f:
            _lib_cache[name] = f.read()
    return _lib_cache[name]


def _raw_symbol(lib, name):
    text = _lib(lib)
    m = re.search(r'\n\t\(symbol "%s"\n' % re.escape(name), text)
    if not m:
        raise KeyError(f'{lib}:{name}')
    return _block(text, m.start() + 2)


_custom = {}


def define_symbol(lib_id, left, right):
    """Register a simple box symbol. left/right are lists of (number, name); None leaves a gap."""
    h = max(len(left), len(right)) * 2.54
    pins, gfx = [], []
    for col, side, x, ang in ((left, 'L', -15.24, 0), (right, 'R', 15.24, 180)):
        for i, entry in enumerate(col):
            if entry is None:
                continue
            num, nm = entry
            y = round(h / 2 - i * 2.54, 2)
            pins.append(dict(type='passive', x=x, y=y, angle=ang, name=nm, number=num))
            gfx.append(f'(pin passive line (at {x} {y} {ang}) (length 2.54) (name "{nm}" (effects (font (size 1 1)))) '
                       f'(number "{num}" (effects (font (size 1 1)))))')
    name = lib_id.split(':')[1]
    body = (f'(symbol "{lib_id}" (exclude_from_sim no) (in_bom yes) (on_board yes)\n'
            f'(property "Reference" "U" (at 0 {h / 2 + 3} 0) (effects (font (size 1.27 1.27))))\n'
            f'(property "Value" "{name}" (at 0 {-h / 2 - 3} 0) (effects (font (size 1.27 1.27))))\n'
            f'(property "Footprint" "" (at 0 0 0) (effects (font (size 1 1)) hide))\n'
            f'(property "Datasheet" "" (at 0 0 0) (effects (font (size 1 1)) hide))\n'
            f'(symbol "{name}_0_1" (rectangle (start -12.7 {h / 2 + 1.27}) (end 12.7 {-h / 2 - 1.27}) '
            f'(stroke (width 0.25) (type default)) (fill (type background))))\n'
            f'(symbol "{name}_1_1" ' + ' '.join(gfx) + '))')
    _custom[lib_id] = (body, pins)


def load_symbol(lib_id):
    """Return (flattened s-expr named lib:name, pins), resolving (extends ...)."""
    if lib_id in _custom:
        return _custom[lib_id]
    lib, name = lib_id.split(':')
    raw = _raw_symbol(lib, name)
    # A symbol can extend a symbol that itself extends another, so follow the chain to the base.
    while True:
        ext = re.search(r'\(extends "([^"]+)"\)', raw)
        if not ext:
            break
        parent = _raw_symbol(lib, ext.group(1))
        base = re.search(r'\(extends "([^"]+)"\)', parent)
        if base:
            raw = raw.replace(ext.group(0), base.group(0))
            continue
        body = re.sub(r'\(symbol "%s_(\d+_\d+)"' % re.escape(ext.group(1)),
                      lambda m: f'(symbol "{name}_{m.group(1)}"', parent)
        raw = body.replace(f'(symbol "{ext.group(1)}"', f'(symbol "{name}"', 1)
    pins = []
    for m in re.finditer(r'\(pin (\w+) \w+\s*\(at ([-\d.]+) ([-\d.]+) (\d+)\).*?'
                         r'\(name "([^"]*)".*?\(number "([^"]*)"', raw, re.S):
        pins.append(dict(type=m.group(1), x=float(m.group(2)), y=float(m.group(3)),
                         angle=int(m.group(4)), name=m.group(5), number=m.group(6)))
    flat = raw.replace(f'(symbol "{name}"', f'(symbol "{lib_id}"', 1)
    return flat, pins


class Schematic:
    def __init__(self, project, title, rev, comment=''):
        self.project, self.title, self.rev, self.comment = project, title, rev, comment
        self.root = uid(project, 'root')
        self.lib = {}
        self.items = []
        self.notes = []
        self.parts = {}

    def add(self, lib_id, ref, value, at, footprint='', nets=None, nc=(), fields=None, dnp=False, in_bom=True):
        """Place a symbol. nets maps pin number -> net name; nc lists no-connect pins.
        Every pin must be accounted for, so a forgotten pin fails loudly."""
        flat, pins = load_symbol(lib_id)
        self.lib[lib_id] = flat
        nets = dict(nets or {})
        x, y = [round(round(v / 1.27) * 1.27, 2) for v in at]
        sid = uid(self.project, ref)
        props = [('Reference', ref), ('Value', value), ('Footprint', footprint), ('Datasheet', '~')]
        props += sorted((fields or {}).items())
        out = [f'(symbol (lib_id "{lib_id}") (at {x} {y} 0) (unit 1)',
               f'(in_bom {"yes" if in_bom else "no"}) (on_board yes) (dnp {"yes" if dnp else "no"})', f'(uuid "{sid}")']
        for i, (k, v) in enumerate(props):
            hide = ' hide' if k not in ('Reference', 'Value') else ''
            out.append(f'(property "{k}" "{v}" (at {x} {y - 3 - 1.5 * i} 0) (effects (font (size 1 1)){hide}))')
        seen = set()
        for p in pins:
            if p['number'] in seen:
                continue
            seen.add(p['number'])
            out.append(f'(pin "{p["number"]}" (uuid "{uid(self.project, ref, "pin", p["number"])}"))')
        out.append(f'(instances (project "{self.project}" (path "/{self.root}" (reference "{ref}") (unit 1))))')
        out.append(')')
        self.items.append('\n'.join(out))
        missing, used = [], set()
        for p in pins:
            n = p['number']
            px, py = round(x + p['x'], 4), round(y - p['y'], 4)
            if n in nets:
                used.add(n)
                self._label(nets[n], px, py, p['angle'], f'{ref}.{n}.{p["x"]}.{p["y"]}')
            elif n in nc or p['name'] in nc:
                used.add(n)
                self.items.append(f'(no_connect (at {px} {py}) (uuid "{uid(self.project, ref, "nc", n)}"))')
            else:
                missing.append(f'{n}:{p["name"]}')
        extra = set(nets) - used
        if missing or extra:
            raise ValueError(f'{ref}: unassigned pins {missing}, unknown pins {sorted(extra)}')
        self.parts[ref] = dict(sid=sid, value=value, footprint=footprint, nets=nets, fields=fields or {}, dnp=dnp, in_bom=in_bom)

    def _label(self, net, x, y, pin_angle, key):
        # A pin's angle points into the symbol body, so the label runs the other way.
        a = (pin_angle + 180) % 360
        just = {0: 'left', 90: 'left', 180: 'right', 270: 'right'}[a]
        self.items.append(f'(global_label "{net}" (shape input) (at {x} {y} {a}) '
                          f'(effects (font (size 1 1)) (justify {just})) (uuid "{uid(self.project, "lab", key)}"))')

    def flag(self, net, at):
        self.add('power:PWR_FLAG', f'#FLG{len([k for k in self.parts if k.startswith("#FLG")]) + 1}',
                 'PWR_FLAG', at, nets={'1': net})

    def note(self, text, at):
        safe = text.replace('"', "'")
        self.notes.append(f'(text "{safe}" (at {at[0]} {at[1]} 0) (effects (font (size 1.27 1.27)) (justify left)) '
                          f'(uuid "{uid(self.project, "note", text[:40], at)}"))')

    def write(self, path):
        libs = '\n'.join(self.lib.values())
        body = '\n'.join(self.notes + self.items)
        text = f'''(kicad_sch (version 20250114) (generator "wifirom_gen") (generator_version "10.0")
(uuid "{self.root}") (paper "A2")
(title_block (title "{self.title}") (rev "{self.rev}") (comment 1 "{self.comment}"))
(lib_symbols
{libs}
)
{body}
(sheet_instances (path "/" (page "1")))
)
'''
        with open(path, 'w', encoding='utf-8') as f:
            f.write(text)
