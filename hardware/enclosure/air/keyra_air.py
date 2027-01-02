#!/usr/bin/env python3
"""Keyra Air: the vented Keyra enclosure with a parallel-motion button. Units: mm.

Every validated number (board, USB, shell, snaps, ring, button feet) is read from ../Keyra.scad, the design
that was printed and accepted. Only what is new here is named below: the vents and the button's two links.

    pip install build123d==0.15.0
    python3 keyra_air.py            writes stl/, print/, Keyra_Air.step and build.json beside this file

tools/check_enclosure.py compares build.json with the sources, so stale print files fail CI.

Frame: origin at the PCB's front edge centre, +Y toward the antenna, +Z up, as in ../Measurements.md.
The button's links are drawn as printed (unloaded); closing the lid pushes them down by PRELOAD.
"""
import hashlib
import itertools
import json
import math
import re
import struct
import uuid
import zipfile
from pathlib import Path
from types import SimpleNamespace

from build123d import (Axis, Box, Circle, Color, Compound, Cone, Cylinder, Plane, Polyline, Pos,
                       Rectangle, RectangleRounded, Rot, SlotOverall, Sphere, export_step, extrude, fillet,
                       make_face, offset, revolve)

HERE = Path(__file__).resolve().parent
K = SimpleNamespace(**{
    name: json.loads(value)  # numbers and lists of numbers; derived values are recomputed below
    for name, value in re.findall(r"^(\w+)\s*=\s*([-\d.\[\], ]+);", (HERE.parent / "Keyra.scad").read_text(), re.M)
})

# --- New: air and heat ----------------------------------------------------------------------------------
# The roof over the chip module opens in echoes of the Contour, and the ribs between them reach down to the
# module as fins: at this size still air moves so slowly that plastic carries more heat than vents alone.
ECHO = [3.1, 7.1]           # slot centre lines, outward from the logo's own line
ECHO_WIDTH = 2.4            # air through a slot grows with the cube of its width; 1.6 mm of roof stays between
SPOKE = 2.4                 # roof left standing across the echoes
SPOKES = [(0, 8), (0, -8), (9, 3.2), (-9, 3.2), (7, -6.5), (-7, -6.5)]   # directions from the logo's centre
RING_LAND = 2.2             # closed roof around the light ring
FIN_GAP = 0.8               # fins to chip module; the board can lift 0.1
FIN_Y = (40.6, 56.4)        # the shielded part of the module; nothing over its antenna
RIB_PITCH = 3.8
RIB_WIDTH = 2.2             # groove and slot width; 1.6 mm of wall stays between two slots
RIB_DEPTH = 0.45            # leaves 0.8 mm of wall at the frame's ear pockets
RIB_BOTTOM, RIB_TOP = 2.4, 15.8
RIB_Y = [13.5 + RIB_PITCH * i for i in range(12)]
RIB_RISE = (10.0, 40.0)     # the grooves grow from the USB end to full height at the chip
INLET_Y = RIB_Y[3:11]       # beside the chip module and the board's middle; kept away from the LED
INLET_TOP = 7.4             # opens below and above the board, under the ledge that carries the frame
OUTLET_Y = RIB_Y[7:11]      # the lid's side, over the chip module
OUTLET_BOTTOM = 12.0
TAIL_X = [-7.6, -3.8, 0.0, 3.8, 7.6]

# --- New: the button's parallel motion --------------------------------------------------------------------
# Two rigid links, one above the other, each with a thin hinge at both ends: a parallelogram. The cap can
# only move straight down, although BOOT sits 5.2 mm off the cap's centre.
PRELOAD = 0.35              # links pushed down at rest: takes up all play, returns the cap
HINGE_T = 0.60              # 0.20 first layer + 4 x 0.10
HINGE_T_LIGHT = 0.50        # the upper link decides how firm the press is: three to choose from
HINGE_T_FIRM = 0.70
HINGE_LEN = 4.6
LINK_T = 2.5                # stiff enough to carry the 5.2 mm offset without twisting
LINK_TOP = 15.2             # upper link's top face, as printed
LINK_GAP = 0.70             # moving to fixed
HINGE_FRONT_X = (6.5, 10.2)
HINGE_HUB_X = (9.2, 11.7)
ANCHOR_Y = (0.6, 6.6)
ANCHOR_TOP = 12.4
WING_Y = (-3.5, -0.5)       # from the button's centre
PEGS = [(-4.0, 3.6), (4.0, 3.6)]
PEG_D = 3.0
CRUSH = 0.12                # crush ribs: a snug fit that does not depend on the printer's hole size
REAR_EAR_Y = 33.6
FRONT_EAR_Y = 9.6           # the front ears start behind the lid's front snaps, whose arms stay whole
HUB_R, HUB_STEP_R, TUBE_R = 7.0, 6.1, K.button_socket_outer_diameter / 2

BX, BY = 0.0, K.boot_xy[1]
LX, LY = K.led_xy
OX, OY = K.boot_xy
PB = K.pcb_bottom
PT = PB + K.pcb_thickness
H = K.case_height
ROOF = H - K.roof_thickness
SEAM = K.shell_seam_z
HALF = K.case_width / 2
INNER = HALF - K.wall
GUIDE = K.guide_base_z
FLANGE_BOTTOM = ROOF - K.button_flange_thickness
TRAVEL = K.button_rest_gap + K.switch_travel
STOP_TOP = FLANGE_BOTTOM - TRAVEL
TIP = PT + K.switch_height + K.button_rest_gap
FRONT_HINGE_Y = (ANCHOR_Y[1], ANCHOR_Y[1] + HINGE_LEN)
HUB_HINGE_Y = (BY + WING_Y[0] - HINGE_LEN, BY + WING_Y[0])
LINK_R = (sum(HUB_HINGE_Y) - sum(FRONT_HINGE_Y)) / 2   # hinge to hinge
EPS = 0.01


def box(x0, x1, y0, y1, z0, z1):
    return Pos((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2) * Box(x1 - x0, y1 - y0, z1 - z0)


def both(x0, x1, *rest):
    """The same box on both sides of the centre line."""
    return [box(x0, x1, *rest), box(-x1, -x0, *rest)]


def cyl(r, z0, z1, x=BX, y=BY, r2=None):
    shape = Cylinder(r, z1 - z0) if r2 is None else Cone(r, r2, z1 - z0)
    return Pos(x, y, (z0 + z1) / 2) * shape


def rounded(w, l, r, x, y, z0, z1):
    return extrude(Pos(x, y, z0) * RectangleRounded(w, l, r), z1 - z0)


def prism(points, axis, a, b):
    """Extrude a polygon along an axis from a to b. Points are the other two coordinates, in xyz order."""
    at = {"x": lambda u, v: (a, u, v), "y": lambda u, v: (u, a, v), "z": lambda u, v: (u, v, a)}[axis]
    direction = {"x": (1, 0, 0), "y": (0, 1, 0), "z": (0, 0, 1)}[axis]
    return extrude(make_face(Polyline(*[at(*p) for p in points], close=True)), amount=b - a, dir=direction)


def capsule_cut(w, h, y0, y1, x=K.native_usb_x, z=K.usb_z):
    face = Plane((x, y0, z), x_dir=(1, 0, 0), z_dir=(0, 1, 0)) * RectangleRounded(w, h, K.usb_corner_radius)
    return extrude(face, amount=y1 - y0, dir=(0, 1, 0))


def fuse(*shapes):
    shapes = [s for s in shapes if s is not None]
    return shapes[0] + shapes[1:] if len(shapes) > 1 else shapes[0]


class Case:
    def __init__(self, dongle=False):
        self.dongle = dongle
        tip_in = K.adapter_socket_mouth_y + K.adapter_insert_depth
        self.adapter_front = tip_in - K.adapter_total_length + K.adapter_male_length
        self.adapter_back = tip_in - K.adapter_male_length
        self.front = tip_in - K.adapter_total_length + K.adapter_projection if dongle else -4.0
        self.collar = K.adapter_bay_width if dongle else K.native_aperture_width
        self.length = K.case_rear - self.front
        self.cy = (K.case_rear + self.front) / 2
        self.outer = self._outer()

    # --- Shell -------------------------------------------------------------------------------------------
    def _outer(self):
        """R2 edges cut off at 45 degrees, so the shell prints without support."""
        lip = K.edge_softening * (1 - math.sin(math.radians(45)))
        body = rounded(K.case_width, self.length, K.corner_radius, 0, self.cy, -lip, H + lip)
        ends = body.faces().sort_by(Axis.Z)
        body = fillet(ends[0].edges() + ends[-1].edges(), K.edge_softening)
        return body & box(-HALF, HALF, self.front, K.case_rear, 0, H)

    def _shell(self, z0, z1, i0, i1):
        shell = self.outer & box(-HALF - 1, HALF + 1, self.front - 1, K.case_rear + 1, z0, z1)
        return shell - rounded(K.case_width - 2 * K.wall, self.length - 2 * K.wall, K.corner_radius - K.wall,
                               0, self.cy, i0, i1)

    def _collar(self, z0, z1):
        w = self.collar / 2 + K.wall
        return self.outer & box(K.native_usb_x - w, K.native_usb_x + w, self.front, K.native_tunnel_end, z0, z1)

    def _port(self):
        x, end = K.native_usb_x, K.native_tunnel_end
        if not self.dongle:
            return [capsule_cut(K.native_aperture_width, K.native_aperture_height, self.front - 1, end + EPS),
                    capsule_cut(K.native_outer_width, K.native_outer_height, self.front - 1,
                                self.front + K.native_outer_recess)]
        half_w, half_h = K.adapter_bay_width / 2, K.adapter_bay_height / 2
        bay = box(x - half_w, x + half_w, self.front + K.adapter_front_lip, self.adapter_back + 0.4,
                  K.usb_z - half_h, K.usb_z + half_h)
        lip = K.adapter_front_lip   # follow the rounded corner, or the bay breaks through it
        bay &= rounded(K.case_width - 2 * lip, self.length - 2 * lip, K.corner_radius - lip, 0, self.cy, 0, H)
        return [capsule_cut(K.male_aperture_width, K.male_aperture_height, self.front - 1, end + EPS), bay] + [
            capsule_cut(K.native_aperture_width, K.native_aperture_height, self.adapter_back - 0.4, end + EPS, x=cx)
            for cx in K.usb_centres]

    def _ears(self, x0, x1, dy, z0, z1):
        cuts = []
        for y0, y1 in ((FRONT_EAR_Y, BY - K.guide_ear_y_offset + K.guide_ear_length / 2),
                       (REAR_EAR_Y - K.guide_ear_length / 2, REAR_EAR_Y + K.guide_ear_length / 2)):
            cuts += both(x0, x1, y0 - dy, y1 + dy, z0, z1)
        return cuts

    # --- Air ---------------------------------------------------------------------------------------------
    def _slot(self, side, at, z0, z1, depth):
        """A vertical round-ended slot cut from outside into a side wall, or into the rear wall."""
        slot = Rot(0, 0, 90) * SlotOverall(z1 - z0, RIB_WIDTH)
        mid = (z0 + z1) / 2
        if side == "rear":
            plane = Plane((at, K.case_rear + 1, mid), x_dir=(1, 0, 0), z_dir=(0, -1, 0))
        else:
            plane = Plane((side * (HALF + 1), at, mid), x_dir=(0, 1, 0), z_dir=(-side, 0, 0))
        return extrude(plane * slot, amount=depth + 1)

    def _grooves(self):
        return ([self._slot(s, y, RIB_BOTTOM, rib_top(y), RIB_DEPTH) for s in (-1, 1) for y in RIB_Y]
                + [self._slot("rear", x, RIB_BOTTOM, RIB_TOP, RIB_DEPTH) for x in TAIL_X])

    def _inlets(self):
        return ([self._slot(s, y, RIB_BOTTOM, INLET_TOP, HALF - 13.1) for s in (-1, 1) for y in INLET_Y]
                + [self._slot("rear", x, RIB_BOTTOM, INLET_TOP, K.wall + 0.1) for x in TAIL_X])

    def _outlets(self):
        return ([self._slot("rear", x, OUTLET_BOTTOM, RIB_TOP, K.wall + 0.1) for x in TAIL_X]
                + [self._slot(s, y, OUTLET_BOTTOM, RIB_TOP, K.wall + 0.1) for s in (-1, 1) for y in OUTLET_Y]
                + [extrude(Pos(0, 0, ROOF - 0.1) * echoes(), 3)])

    # --- Printed parts, in assembly position ---------------------------------------------------------------
    def base(self):
        w, x = self.collar / 2 + K.wall, K.native_usb_x
        shell = self._shell(0, SEAM, K.floor_thickness, H)
        add = both(13.32, 14.72, 6, 56, K.floor_thickness, PB)
        add.append(cyl(K.boot_support_diameter / 2, K.floor_thickness, PB, OX, OY))
        add += [rounded(2.4, 1.0, 0.4, s * 13.45, y, K.floor_thickness, PT + 0.2)
                for s in (-1, 1) for y in (-0.7, K.pcb_length + 0.7)]
        add.append(self._collar(K.floor_thickness, SEAM))
        add += both(K.pcb_width / 2 + K.board_clearance, INNER, 9.5, 51, GUIDE - 1.8, GUIDE)
        cut = self._port()
        j = K.joint_clearance
        cut += self._ears(12.1, K.guide_ear_outer_x + j, K.frame_ear_y_clearance, GUIDE, H)
        deep = K.usb_socket_depth_clearance
        cut.append(box(x - w - j, x + w + j, self.front - EPS, K.native_tunnel_end + deep, K.usb_z, H))
        face = w + 2 * j + K.usb_bridge_face_overlap
        cut.append(box(x - face, x + face, self.front - EPS, self.front + K.usb_bridge_face_depth + deep, K.usb_z, H))
        half = K.snap_arm_width / 2 + K.snap_pocket_side_clearance
        for y in K.snap_y:
            cut += both(INNER - 0.225, INNER + 0.725, y - half, y + half, *self._snap_pocket())
        for y, l in zip(K.retainer_y, K.retainer_lengths):
            cut += both(K.retainer_x - K.retainer_width / 2 - j, K.retainer_x + K.retainer_width / 2 + j,
                        y - l / 2 - j, y + l / 2 + j, PT + K.pcb_vertical_clearance - K.retainer_socket_depth_clearance, H)
        part = fuse(shell, *add) - (cut + self._grooves() + self._inlets())
        if self.dongle:  # the coupler's seat
            part += self.outer & box(x - 4.5, x + 4.5, self.adapter_front + 0.5, self.adapter_back - 0.5,
                                     K.floor_thickness, K.usb_z - K.adapter_housing_height / 2)
        return part

    def _snap_pocket(self):
        start = INNER - K.snap_arm_clearance - K.snap_arm_thickness / 2
        hook = INNER - K.snap_arm_clearance + K.snap_deflection
        retain = ROOF - K.snap_arm_length + 1.2 - (INNER - start) * 0.35 / (hook - start)
        step = K.closure_design_layer_height
        return ROOF - K.snap_arm_length + 0.15, math.ceil((retain + K.snap_pocket_axial_clearance) / step) * step

    def _snap_arm(self, s, y):
        x = INNER - K.snap_arm_clearance - K.snap_arm_thickness / 2
        t, z, half = K.snap_arm_thickness / 2, ROOF - K.snap_arm_length, K.snap_arm_width / 2
        arm = box(x - t, x + t, y - half, y + half, z, ROOF + 0.03)
        hook = prism([(x, z), (x + t + K.snap_deflection, z + 0.35), (x + t + K.snap_deflection, z + 0.85),
                      (x, z + 1.2)], "y", y - half, y + half)
        root = rounded(2 * t + K.snap_root_extra_width, 2 * half, K.snap_root_radius, x - 0.25, y,
                       ROOF - K.snap_root_height, ROOF + 0.03)
        part = fuse(arm, hook, root)
        return part if s > 0 else part.mirror(Plane.YZ)

    def lid_shell(self):
        w, x, j = self.collar / 2 + K.wall, K.native_usb_x, K.joint_clearance
        shell = self._shell(SEAM, H, SEAM - 1, ROOF)
        face = w + j + K.usb_bridge_face_overlap
        add = [self._collar(K.usb_z, ROOF + EPS),
               self.outer & box(x - face, x + face, self.front, self.front + K.usb_bridge_face_depth, K.usb_z, ROOF + EPS)]
        add += [self._snap_arm(s, y) for s in (-1, 1) for y in K.snap_y]
        for s in (-1, 1):
            for y, l in zip(K.retainer_y, K.retainer_lengths):
                add.append(rounded(K.retainer_width, l, 0.6, s * K.retainer_x, y, PT + K.pcb_vertical_clearance, ROOF + EPS))
                add.append(box(*sorted((s * 12.4, s * (INNER + 0.1))), y - l / 2, y + l / 2, SEAM, ROOF + EPS))
        add += fins()
        # Pads over the upper link's anchor: they hold its front edge down when the button is pressed.
        add += both(5.5, 9.5, 1.0, 3.4, LINK_TOP + 0.05, ROOF + EPS)
        r = K.light_collector_diameter / 2 + K.fit_clearance
        add.append(cyl(r + K.light_baffle_wall, K.collector_baffle_bottom, ROOF + EPS, LX, LY)
                   - cyl(K.ring_flange_diameter / 2 + K.fit_clearance, 0, H))
        cut = [cyl(K.ring_outer_diameter / 2 + K.ring_radial_clearance, ROOF - EPS, H + 1),
               cyl(K.ring_flange_diameter / 2 + K.ring_flange_clearance, ROOF - K.ring_flange_thickness, ROOF,
                   r2=K.ring_outer_diameter / 2 + K.ring_flange_clearance),
               cyl(r, PT, ROOF, LX, LY)]
        cut += self._ears(12.1, K.guide_ear_outer_x + j, K.frame_ear_y_clearance, SEAM - EPS,
                          GUIDE + K.guide_floor + K.frame_seat_clearance)
        cut += self._port()
        cut.append(prism(contour(K.logo_stroke / 2), "z", H - K.logo_depth, H + 1))
        cut.append(self._logo_volume())
        return fuse(shell, *add) - (cut + self._grooves() + self._outlets())

    def _logo_volume(self):
        z = H - K.logo_depth
        wider = offset(_plan(contour(K.logo_stroke / 2)), K.logo_colour_support_margin)
        return extrude(Pos(0, 0, z - K.logo_colour_thickness) * wider, K.logo_colour_thickness)

    def logo_colour(self):
        return self._logo_volume()


def rib_top(y):
    """Grooves grow towards the chip."""
    u = min(1.0, max(0.0, (y - RIB_RISE[0]) / (RIB_RISE[1] - RIB_RISE[0])))
    return RIB_BOTTOM + 2.6 + (RIB_TOP - RIB_BOTTOM - 2.6) * u * u * (3 - 2 * u)


def echoes():
    """Plan of the roof slots: rings parallel to the logo, cut by spokes, clear of the ring and the lid's snaps."""
    shield = _plan(contour_path())
    lx, ly = K.logo_xy
    keep = [_disc(K.ring_flange_diameter / 2 + RING_LAND)]
    keep += [Pos(lx, ly) * Rot(0, 0, math.degrees(math.atan2(v, u))) * Pos(15, 0) * Rectangle(30, SPOKE) for u, v in SPOKES]
    # Nothing over the lid's snaps and board retainers: they grow from the roof.
    roots = [(y, K.snap_arm_width / 2 + 0.8) for y in K.snap_y] + [(y, n / 2 + 0.4) for y, n in zip(K.retainer_y, K.retainer_lengths)]
    keep += [_rect(*sorted((s * 11.7, s * 20)), y - half, y + half) for s in (-1, 1) for y, half in roots]
    rings = []
    for d in ECHO:
        ring = offset(shield, d + ECHO_WIDTH / 2) - offset(shield, d - ECHO_WIDTH / 2)
        rings += [f for f in (ring & _rect(-20, 20, 20, K.case_rear - 2.2)) - keep if f.area > 3]
    soft = ECHO_WIDTH / 2 - 0.3     # round the ends and corners: nothing sharp to catch a finger or start a crack
    rings = [f for ring in rings for f in offset(offset(ring, -soft), soft).faces() if f.area > 3]
    return rings[0] + rings[1:]


def fins():
    """What is left of the roof over the chip module, continued down to just above it."""
    bottom = PT + K.module_height + FIN_GAP
    plan = _rect(-K.module_width / 2 + 0.4, K.module_width / 2 - 0.4, *FIN_Y) - echoes()
    return [extrude(Pos(0, 0, bottom) * f, ROOF + EPS - bottom) for f in plan.faces() if f.area > 3]


def contour_path():
    """Centre line of the logo on the lid, from one end of its gap to the other."""
    def bezier(p0, p1, p2, p3, t):
        return [(1 - t)**3 * a + 3 * (1 - t)**2 * t * b + 3 * (1 - t) * t * t * c + t**3 * d
                for a, b, c, d in zip(p0, p1, p2, p3)]
    n = 24
    path = [(72.3, 31.37), (75.5, 33), (75.5, 44)]
    path += [bezier((75.5, 44), (75.5, 60), (64, 73), (50, 80), i / n) for i in range(1, n + 1)]
    path += [bezier((50, 80), (36, 73), (24.5, 60), (24.5, 44), i / n) for i in range(1, n + 1)]
    path += [(24.5, 33), (50, 20), (63.8, 27.04)]
    k = K.logo_height / 60
    path = [(K.logo_xy[0] + (x - 50) * k, K.logo_xy[1] + (50 - y) * k) for x, y in path]
    return path


def contour(radius):
    """Outline of the Contour: the open logo path (docs/brand/BRAND.md) with round caps and joins."""
    path = contour_path()
    heading = [math.atan2(b[1] - a[1], b[0] - a[0]) for a, b in zip(path, path[1:])]

    def side(points, angles):
        """Left-hand offset: an arc round the outside of a turn, a mitre on the inside."""
        out = []
        for i, (x, y) in enumerate(points[:-1]):
            if i:
                turn = math.remainder(angles[i] - angles[i - 1], math.tau)
                if turn > 0:
                    mid, d = angles[i - 1] + turn / 2, radius / math.cos(turn / 2)
                    out.append((x - d * math.sin(mid), y + d * math.cos(mid)))
                    continue
                steps = max(1, round(abs(turn) / 0.2))
                spread = [angles[i - 1] + turn * j / steps for j in range(steps + 1)]
            else:
                spread = [angles[0]]
            out += [(x - radius * math.sin(a), y + radius * math.cos(a)) for a in spread]
        x, y = points[-1]
        out += [(x - radius * math.sin(a), y + radius * math.cos(a))
                for a in (angles[-1] - math.pi * j / 12 for j in range(12))]
        return out

    return side(path, heading) + side(path[::-1], [a + math.pi for a in heading[::-1]])


# --- The button and its parallel motion ---------------------------------------------------------------------
def button():
    """The accepted cap, feet and BOOT post; the flange is now a full disc, which also hides the ring's gap."""
    top = H + K.button_protrusion
    chamfer, r = K.button_entry_chamfer, K.button_diameter / 2
    bottom = GUIDE + K.spring_thickness - K.spring_preload
    shank = cyl(K.button_shank_diameter / 2, bottom, FLANGE_BOTTOM + EPS) & box(K.button_shank_flat_x, 9, 0, 60, 0, 30)
    tip = cyl(K.contact_pad_diameter / 2, TIP, FLANGE_BOTTOM + EPS, OX, OY)
    tip = fillet(tip.faces().sort_by(Axis.Z)[0].edges(), K.contact_edge_radius)
    part = fuse(cyl(K.button_flange_diameter / 2, FLANGE_BOTTOM, ROOF), cyl(r, ROOF - EPS, top - chamfer),
                cyl(r, top - chamfer, top, r2=r - chamfer), shank, tip)
    dish = ((K.thumb_dish_diameter / 2)**2 + K.thumb_dish_depth**2) / (2 * K.thumb_dish_depth)
    cut = [Pos(BX, BY, top + dish - K.thumb_dish_depth) * Sphere(dish)]
    width = K.centring_leaf_width / 2
    for a in K.centring_angles:
        slot = width + K.centring_leaf_slot_clearance
        cut.append(Pos(BX, BY, 0) * Rot(0, 0, a) * box(K.centring_leaf_relief_radius, 6.5, -slot, slot,
                                                       bottom - EPS, K.centring_leaf_root_z))
    part = part - cut
    z, h, outer = K.centring_leaf_tip_z, K.centring_contact_height / 2, K.centring_leaf_outer_radius
    reach = K.button_socket_bore_diameter / 2 + K.centring_leaf_preload - 0.8
    feet = []
    for a in K.centring_angles:
        place = Pos(BX, BY, 0) * Rot(0, 0, a)
        feet += [place * box(outer - K.centring_leaf_thickness, outer, -width, width, z, K.centring_leaf_root_z + 0.05),
                 place * cyl(outer - reach, z, z + h, reach, 0, r2=0.8), place * cyl(0.8, z + h, z + 2 * h, reach, 0)]
    return fuse(part, *feet)


def _plan(points):
    return make_face(Polyline(*[(x, y, 0) for x, y in points], close=True))


def _rect(x0, x1, y0, y1):
    return _plan([(x0, y0), (x1, y0), (x1, y1), (x0, y1)])


def _disc(r, x=BX, y=BY):
    return Pos(x, y) * Circle(r)


def _collector_gap():
    """What the links leave free for the light ring's collector and the lid's light baffle around it."""
    baffle = K.light_collector_diameter / 2 + K.fit_clearance + K.light_baffle_wall
    return [_disc(K.light_collector_diameter / 2 + LINK_GAP, LX, LY),
            _disc(baffle + 0.6, LX, LY) - _disc(K.ring_flange_diameter / 2 - 0.3)]


def link(upper, hinge=HINGE_T):
    """One link as (sheet, {"plate", "hub", "anchor"}): a thin sheet, and the stiff blocks that leave only the
    four hinge strips flexible. The lower link grows up from its sheet, the upper one down, so both print flat."""
    def slab(plan, d0, d1):
        z0, z1 = (LINK_TOP - d1, LINK_TOP - d0) if upper else (GUIDE + d0, GUIDE + d1)
        return extrude(Pos(0, 0, z0) * plan, z1 - z0)

    (f0, f1), (h0, h1) = FRONT_HINGE_Y, HUB_HINGE_Y
    narrow, wide = HINGE_FRONT_X[1], HINGE_HUB_X[1]
    half = [(narrow, f1), (narrow, 15.3), (wide, 17.3), (wide, h0)]
    plate = _plan(half + [(-x, y) for x, y in half[::-1]]) - _collector_gap()
    wings = _rect(-wide, wide, BY + WING_Y[0], BY + WING_Y[1])
    if upper:
        plate -= _disc(K.button_flange_diameter / 2 + 0.5)   # the flange comes down past the plate
        bore = _disc(K.button_socket_bore_diameter / 2 + 0.2)
        wings -= bore
        hub = wings + (_disc(HUB_R) - bore)
        anchor = _rect(-narrow, narrow, *ANCHOR_Y)
    else:
        hub = wings + _disc(TUBE_R)
        anchor = _rect(-11.9, 11.9, *ANCHOR_Y)
    strips = [_rect(*sorted((s * a, s * b)), y0 - 0.1, y1 + 0.1)
              for s in (-1, 1) for (a, b), (y0, y1) in ((HINGE_FRONT_X, FRONT_HINGE_Y), (HINGE_HUB_X, HUB_HINGE_Y))]
    sheet = slab(plate + [hub, anchor, *strips], 0, hinge)
    # Coves where a thin strip meets a thick block: no sharp corner to crack from.
    r, coves = 0.6, []
    for (a, b), ys in ((HINGE_FRONT_X, FRONT_HINGE_Y), (HINGE_HUB_X, HUB_HINGE_Y)):
        for y, way in ((ys[0], 1), (ys[1], -1)):
            arc = [(y + way * r * (1 - math.sin(t)), hinge + r * (1 - math.cos(t)))
                   for t in (math.pi / 2 * i / 8 for i in range(9))]
            pts = [(y - way * 0.05, hinge - 0.05), (y + way * r, hinge - 0.05)] + arc + [(y - way * 0.05, hinge + r)]
            pts = [(u, LINK_TOP - d if upper else GUIDE + d) for u, d in pts]
            for s in (-1, 1):
                coves.append(prism(pts, "x", *sorted((s * a, s * b))))
    post = K.contact_pad_diameter / 2 + K.carrier_stem_clearance
    clear = cyl(post, 0, H, OX, OY)
    blocks = {"plate": slab(plate, hinge - EPS, LINK_T), "anchor": None, "hub": slab(wings, hinge - EPS, LINK_T)}
    if upper:
        ring = _disc(HUB_R) - bore
        seat = LINK_TOP - TUBE_TOP
        skirt = _disc(HUB_R) - _disc(HUB_STEP_R + 0.06)
        hub_body = [slab(ring, hinge - EPS, seat), slab(skirt, seat - EPS, seat + 0.9)]
        ribs = [Pos(BX, BY, TUBE_TOP - 0.45) * Rot(0, 0, a) * Pos(HUB_STEP_R + 0.06 + 0.25 - CRUSH, 0, 0) * Cylinder(0.25, 0.9)
                for a in (50, 90, 135, 180, 225, 270, 310)]
        blocks["hub"] = (fuse(blocks["hub"], *hub_body, *ribs)) - clear
        holes = [cyl(PEG_D / 2 + 0.06, 0, H, x, y) for x, y in PEGS]
        pins = [Pos(x, y, (ANCHOR_TOP + LINK_TOP) / 2) * Rot(0, 0, a) * Pos(PEG_D / 2 + 0.06 + 0.25 - CRUSH, 0, 0)
                * Cylinder(0.25, LINK_TOP - ANCHOR_TOP) for x, y in PEGS for a in (90, 210, 330)]
        blocks["anchor"] = fuse(slab(anchor, 0, LINK_TOP - ANCHOR_TOP) - holes, *pins)
        sheet = sheet - holes
    else:
        bore = (cyl(K.button_socket_bore_diameter / 2, DISC_TOP, H)
                & box(K.button_shank_flat_x - K.button_radial_clearance, 9, 0, 60, 0, 30))
        r0, lip = K.button_socket_bore_diameter / 2, K.button_socket_lip_projection
        bead = prism([(r0 + 0.1, LIP_BOTTOM - 0.1), (r0, LIP_BOTTOM), (r0 - lip, LIP_BOTTOM + lip), (r0, LIP_BOTTOM + 2 * lip),
                      (r0 + 0.1, LIP_BOTTOM + 2 * lip)], "y", 0, EPS)
        bead = revolve(Pos(BX, BY, 0) * bead.faces().sort_by(Axis.Y)[0], Axis((BX, BY, 0), (0, 0, 1)))
        tube = fuse(cyl(TUBE_R, GUIDE + hinge - EPS, TUBE_TOP - 1.0), cyl(HUB_STEP_R, TUBE_TOP - 1.0 - EPS, TUBE_TOP)) - bore
        wings_cut = [cyl(TUBE_R - 0.2, 0, H), cyl(HUB_R + 0.35, TUBE_TOP - 1.0, H)]  # the upper hub's skirt sits here
        blocks["hub"] = fuse(blocks["hub"] - wings_cut, tube, bead) - clear
        blocks["anchor"] = slab(anchor, 0, ANCHOR_TOP - GUIDE)
    return sheet - clear, blocks, coves


DISC_TOP = GUIDE + K.spring_thickness - K.spring_preload + PRELOAD           # carries the cap's shank
LIP_BOTTOM = K.centring_leaf_tip_z + K.centring_contact_height + K.button_socket_axial_clearance + PRELOAD
TUBE_TOP = LIP_BOTTOM + 2 * K.button_socket_lip_projection


def frame():
    """The fixed part of the mechanism: rails, ears, the collar under the light ring and the three stops."""
    y0, y1, top = BY + 0.3, BY + 11.5, GUIDE + K.guide_floor
    flange = K.button_flange_diameter / 2 + K.button_radial_clearance
    front_ear = BY - K.guide_ear_y_offset
    add = [rounded(28.5, y1 - y0, 1.0, 0, (y0 + y1) / 2, GUIDE, top)]
    for s in (-1, 1):
        inner = [(10.9, 3.2), (12.4, 3.2), (12.4, 9.6), (14.25, 9.6), (14.25, y0 + 1.5), (12.4, y0 + 1.5), (12.4, 16.4), (10.9, 14.4)]
        add.append(prism([(s * x, y) for x, y in inner], "z", GUIDE, top))
    add += both(12.1, K.guide_ear_outer_x, FRONT_EAR_Y, front_ear + K.guide_ear_length / 2, GUIDE, top)
    add += both(12.1, K.guide_ear_outer_x, REAR_EAR_Y - K.guide_ear_length / 2, REAR_EAR_Y + K.guide_ear_length / 2, GUIDE, top)
    seat = ROOF - K.ring_flange_thickness - K.ring_seat_clearance
    add.append(cyl(K.guide_outer_diameter / 2, GUIDE, seat) & box(-20, 20, y0, y1, 0, 30))
    cut = [cyl(HUB_R + 0.5, 0, H), cyl(flange, STOP_TOP - 0.3, H)]
    locators = []
    for y in (front_ear, REAR_EAR_Y):
        cut += both(K.guide_ear_outer_x - 1.6, 17, y + 0.3, y + 0.3 + K.frame_locator_length, GUIDE - EPS, H)
        cut += both(K.guide_ear_outer_x - 1.6, 17, y + 0.3 - K.frame_locator_slot, y + 0.3, GUIDE - EPS, H)
        locators += [_locator(s, y) for s in (-1, 1)]
    cut.append(prism([(9.8, BY + 9.0), (11.8, BY + 9.0), (10.8, BY + 7.4)], "z", top - 0.4, top + 1))  # arrow: USB
    part = fuse(*add) - cut
    stops = []
    for a in (14, 90, 166):
        pad = Pos(BX, BY, 0) * Rot(0, 0, a) * box(HUB_R + 0.5, flange, -1.5, 1.5, STOP_TOP - 0.4, STOP_TOP)
        stops.append((pad & cyl(flange + 0.1, 0, H) & box(-20, 20, y0, y1, 0, 30)) - cyl(HUB_R + 0.5, 0, H))
    pegs = [fuse(cyl(PEG_D / 2, ANCHOR_TOP - 0.1, LINK_TOP - 0.9, x, y),
                 cyl(PEG_D / 2, LINK_TOP - 0.9, LINK_TOP - 0.3, x, y, r2=PEG_D / 2 - 0.6)) for x, y in PEGS]
    return fuse(part, *stops, *locators, *pegs)


def _locator(s, y):
    """The accepted design's springy ear: it takes up the play between the frame and the shell."""
    outer, n = K.guide_ear_outer_x, 8
    inner = [(outer - K.frame_locator_thickness - 0.4 * (1 - i / n)**3, y + 4.35 - (K.frame_locator_length + 0.05) * i / n)
             for i in range(n + 1)]
    arm = prism([(s * u, v) for u, v in [(outer, y + 4.35)] + inner + [(outer, y + 0.3)]], "z", GUIDE, GUIDE + K.frame_locator_height)
    reach = outer + K.joint_clearance + K.frame_locator_preload
    nose = prism([(s * u, v) for u, v in [(outer - 0.2, GUIDE), (outer, GUIDE), (reach, GUIDE + 0.5),
                                          (reach, GUIDE + K.frame_locator_height - 0.5), (outer, GUIDE + K.frame_locator_height),
                                          (outer - 0.2, GUIDE + K.frame_locator_height)]], "y", y + 0.35, y + 1.75)
    return arm + nose


def mechanism():
    sheet, blocks, coves = link(False)
    return fuse(frame(), sheet, *blocks.values(), *coves)


def upper_link(hinge=HINGE_T, dots=2):
    """dots: 1 light, 2 standard, 3 firm. The three look the same once printed."""
    sheet, blocks, coves = link(True, hinge)
    marks = [cyl(0.7, LINK_TOP - 0.4, LINK_TOP + 1, 1.9 * (i - (dots - 1) / 2), PEGS[0][1]) for i in range(dots)]
    return fuse(sheet, *blocks.values(), *coves) - marks


def check(name, case_parts):
    """Refuse to write files for parts that collide, at rest or anywhere in the press."""
    low, up = link(False)[1], link(True)[1]
    r0, r1 = K.ring_outer_diameter / 2, K.button_diameter / 2 + K.optical_button_clearance
    ring = fuse(cyl(r0, ROOF, H) - cyl(r1, 0, 30),
                cyl(K.ring_flange_diameter / 2, ROOF - K.ring_flange_thickness, ROOF, r2=r0)
                - cyl(K.button_flange_diameter / 2 + K.optical_flange_clearance, 0, 30),
                cyl(K.light_collector_diameter / 2, PT + K.led_height + K.led_light_gap, ROOF - K.collector_taper_height, LX, LY))
    board = fuse(box(-K.pcb_width / 2, K.pcb_width / 2, 0, K.pcb_length, PB, PT),
                 box(-9, 9, 39.15, 58.65, PT, PT + K.module_height), box(-9, 9, 57, K.pcb_total_length, PT, PT + 1),
                 *[box(x - K.usb_width / 2, x + K.usb_width / 2, -0.634, 6.17, PT, 8.81) for x in K.usb_centres],
                 box(3.05, 7.26, 31.87, 35.08, PT, PT + K.switch_height),                        # RST
                 box(3.05, 7.26, 26.6, 29.84, PT, PT + K.switch_body_visual_height),             # BOOT
                 box(LX - 2.5, LX + 2.5, LY - 2.5, LY + 2.5, PT, PT + K.led_height))
    fixed = {"base": case_parts["Base"], "lid": case_parts["Top_Shell"], "ring": ring, "board": board,
             "frame": fuse(frame(), low["anchor"]), "upper anchor": up["anchor"]}
    snug = {("frame", "base"), ("frame", "lid"), ("frame", "upper anchor"), ("lower hub", "cap"), ("lower hub", "upper hub")}
    front = sum(FRONT_HINGE_Y) / 2
    for press in (0, TRAVEL / 2, TRAVEL):
        down = PRELOAD + press
        tilt = Rot(-math.degrees(math.asin(down / LINK_R)), 0, 0)
        moving = {"cap": Pos(0, 0, -press) * button(), "lower hub": Pos(0, 0, -down) * low["hub"],
                  "upper hub": Pos(0, 0, -down) * up["hub"]}
        for key, plate, z in (("lower plate", low["plate"], GUIDE), ("upper plate", up["plate"], LINK_TOP)):
            moving[key] = Pos(0, front, z) * tilt * Pos(0, -front, -z) * plate
        now = {**fixed, **moving}
        for a, b in itertools.combinations(now, 2):
            if press and a in fixed and b in fixed:
                continue
            common = now[a] & now[b]
            volume = common.volume if common else 0
            if volume > (0.45 if {(a, b), (b, a)} & snug else 0.01):
                raise SystemExit(f"{name}: {a} and {b} overlap by {volume:.2f} mm3 at {press:.2f} mm of press")
    print(f"{name}: no collisions from rest to the stop", flush=True)


FLIP = Pos(0, 0, H) * Rot(180, 0, 0)
LINK_FLIP = Pos(0, 0, LINK_TOP) * Rot(180, 0, 0)
ON_BED = {"Base": Pos(0, 0, 0), "Top_Shell": FLIP, "Logo_Colour": FLIP, "Mechanism": Pos(0, 0, -GUIDE),
          "Link": LINK_FLIP, "Link_Light": LINK_FLIP, "Link_Firm": LINK_FLIP, "Button": Pos(0, 0, H + K.button_protrusion) * Rot(180, 0, 0)}


# --- Files ---------------------------------------------------------------------------------------------------
def mesh(part):
    """One watertight mesh: faces are tessellated one by one, so their shared edge points are welded here."""
    points, triangles = part.tessellate(0.012, 0.12)
    index, where, out = {}, [], []
    for p in points:
        where.append(index.setdefault(tuple(round(v, 4) + 0.0 for v in (p.X, p.Y, p.Z)), len(index)))
    for t in triangles:
        t = tuple(where[i] for i in t)
        if len(set(t)) == 3:
            out.append(t)
    return list(index), out


def write_stl(path, points, triangles):
    rows = bytearray(f"Keyra Air {path.stem}".encode().ljust(80) + struct.pack("<I", len(triangles)))
    for t in triangles:
        a, b, c = (points[i] for i in t)
        u, v = [q - p for p, q in zip(a, b)], [q - p for p, q in zip(a, c)]
        n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        size = math.hypot(*n) or 1
        rows += struct.pack("<12fH", *(q / size for q in n), *a, *b, *c, 0)
    path.write_bytes(rows)


def write_project(path, objects):
    """A slicer project with the accepted print's own settings (../print/01_Body_PETG.3mf) and these meshes.
    objects: {name: [(part name, mesh, filament)]}, laid out left to right on the plate."""
    uid = lambda *k: str(uuid.uuid5(uuid.NAMESPACE_URL, "keyra-air/" + "/".join(map(str, k))))
    head = "<?xml version='1.0' encoding='utf-8'?>\n"
    core = 'xmlns="http://schemas.microsoft.com/3dmanufacturing/core/2015/02"'
    production = 'xmlns:p="http://schemas.microsoft.com/3dmanufacturing/production/2015/06"'
    kind = "http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel"
    files, resources, items, links, settings, instances, number, x = {}, "", "", "", "", "", 0, 12.0
    for name, members in objects.items():
        bodies, components, config = "", "", ""
        lo = [min(p[i] for _, (pts, _), _ in members for p in pts) for i in range(3)]
        hi = [max(p[i] for _, (pts, _), _ in members for p in pts) for i in range(3)]
        for part, (pts, tris), filament in members:
            number += 1
            bodies += (f'<object id="{number}" type="model"><mesh><vertices>'
                       + "".join('<vertex x="%.4f" y="%.4f" z="%.4f"/>' % p for p in pts) + "</vertices><triangles>"
                       + "".join('<triangle v1="%d" v2="%d" v3="%d"/>' % t for t in tris) + "</triangles></mesh></object>")
            components += (f'<component objectid="{number}" p:path="/3D/Objects/{name}.model" p:UUID="{uid(name, part)}" '
                           'transform="1 0 0 0 1 0 0 0 1 0 0 0"/>')
            config += (f'<part id="{number}" subtype="normal_part"><metadata key="name" value="{part}"/>'
                       f'<metadata key="extruder" value="{filament}"/></part>')
        number += 1
        files[f"3D/Objects/{name}.model"] = f'{head}<model {core} unit="millimeter"><resources>{bodies}</resources></model>'
        resources += f'<object id="{number}" type="model" p:UUID="{uid(name)}"><components>{components}</components></object>'
        at = (x - lo[0], 110 - (lo[1] + hi[1]) / 2, -lo[2])
        items += (f'<item objectid="{number}" printable="1" p:UUID="{uid(name, "item")}" '
                  f'transform="1 0 0 0 1 0 0 0 1 {at[0]:.4f} {at[1]:.4f} {at[2]:.4f}"/>')
        x += hi[0] - lo[0] + 7
        links += f'<Relationship Target="/3D/Objects/{name}.model" Id="rel-{number}" Type="{kind}"/>'
        settings += (f'<object id="{number}"><metadata key="name" value="{name}"/>'
                     f'<metadata key="extruder" value="1"/>{config}</object>')
        instances += (f'<model_instance><metadata key="object_id" value="{number}"/>'
                      '<metadata key="instance_id" value="0"/></model_instance>')
    with zipfile.ZipFile(HERE.parent / "print" / "01_Body_PETG.3mf") as accepted:
        keep = {n: accepted.read(n) for n in ("[Content_Types].xml", "_rels/.rels", "Metadata/project_settings.config")}
    files["3D/3dmodel.model"] = (f'{head}<model {core} {production} unit="millimeter" requiredextensions="p">'
                                 '<metadata name="Application">BambuStudio-02.04.00.02</metadata>'   # opens without a version warning
                                 f'<metadata name="BambuStudio:3mfVersion">1</metadata><resources>{resources}</resources>'
                                 f"<build>{items}</build></model>")
    files["3D/_rels/3dmodel.model.rels"] = (
        f'{head}<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">{links}</Relationships>')
    files["Metadata/model_settings.config"] = (
        f'{head}<config>{settings}<plate><metadata key="plater_id" value="1"/>'
        f'<metadata key="plater_name" value="{path.stem}"/>{instances}</plate></config>')
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        for name, data in {**keep, **files}.items():
            z.writestr(zipfile.ZipInfo(name, (2027, 1, 1, 0, 0, 0)), data, zipfile.ZIP_DEFLATED)


def main():
    sources = {n: hashlib.sha256((HERE / n).read_bytes()).hexdigest() for n in ("keyra_air.py", "../Keyra.scad")}
    shared = {"Mechanism": mechanism(), "Link_Light": upper_link(HINGE_T_LIGHT, 1), "Link": upper_link(),
              "Link_Firm": upper_link(HINGE_T_FIRM, 3), "Button": button()}
    for folder in ("stl", "print"):
        (HERE / folder).mkdir(exist_ok=True)
    report, flat = {}, {}

    def add(key, name, part):
        if len(part.solids()) != 1 or not part.is_valid:
            raise SystemExit(f"{key}: {len(part.solids())} solids, valid={part.is_valid}")
        flat[key] = mesh(ON_BED[name] * part)
        size = part.bounding_box().size
        report[key] = [round(v, 2) for v in (size.X, size.Y, size.Z)]
        print(f"{key:22s} {part.volume / 1000:6.2f} cm3  {report[key]}", flush=True)

    for name, part in shared.items():
        add(name, name, part)
    one = lambda name: [(name, flat[name], 1)]
    write_project(HERE / "print" / "1_Button_PETG.3mf", {name: one(name) for name in shared})
    for version in ("Cable", "Dongle"):
        case = Case(version == "Dongle")
        shell = {"Base": case.base(), "Top_Shell": case.lid_shell(), "Logo_Colour": case.logo_colour()}
        check(version, shell)
        for name, part in shell.items():
            add(f"{version}/{name}", name, part)
        add(f"Top_{version}", "Top_Shell", shell["Top_Shell"] + shell["Logo_Colour"])   # one piece, one colour
        flat[f"Base_{version}"], report[f"Base_{version}"] = flat[f"{version}/Base"], report[f"{version}/Base"]
        write_project(HERE / "print" / f"2_Case_{version}_PETG.3mf", {
            "Base": [("Base", flat[f"{version}/Base"], 1)],
            "Top": [("Top_Shell", flat[f"{version}/Top_Shell"], 1), ("Logo_Colour", flat[f"{version}/Logo_Colour"], 2)]})
        if version == "Cable":
            whole = {**shell, **{n: shared[n] for n in ("Mechanism", "Link", "Button")}}
            for name, part in whole.items():
                part.label = name
                part.color = Color("black" if name == "Logo_Colour" else "slategray" if name in shared and name != "Button" else "ivory")
            export_step(Compound(label="Keyra_Air", children=list(whole.values())), HERE / "Keyra_Air.step",
                        write_pcurves=False, timestamp="2027-01-01T00:00:00")
    prints = {name: report[name] for name in sorted(report) if "/" not in name}
    for name in prints:
        write_stl(HERE / "stl" / f"{name}.stl", *flat[name])
    (HERE / "build.json").write_text(json.dumps({"sources": sources, "parts_mm": prints}, indent=1) + "\n")


if __name__ == "__main__":
    main()
