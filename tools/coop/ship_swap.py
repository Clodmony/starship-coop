#!/usr/bin/env python3
"""Puts another ship in place of the player's Arwing (or the wingmen's ships, the Landmaster, the Blue Marine, an
enemy ship or a boss drawn from one display list) as a small mod archive.

    python tools/coop/ship_swap.py --list                          # ships this tool can put in place
    python tools/coop/ship_swap.py --ship starwolf                 # writes mods/ship-swap.o2r next to sf64.o2r
    python tools/coop/ship_swap.py --model myship.o2r              # your own model, in the mod format, in place of the Arwing
    python tools/coop/ship_swap.py --model ship.obj --auto-fit     # an .obj, .gltf or .glb file with PNG textures
    python tools/coop/ship_swap.py --model ship.obj --slot starwolf --auto-fit     # --slot: see --list or --help
    python tools/coop/ship_swap.py --model myship.o2r --info       # show what would be written, write nothing
    python tools/coop/ship_swap.py --model myship.o2r --preview ship.png   # PNG: the placed model and the Arwing box
    python tools/coop/ship_swap.py --remove                        # deletes it again
    python tools/coop/ship_swap.py --ship katt --o2r D:/game/sf64.o2r --out D:/game/mods/ship-swap.o2r

The game reads every .o2r file in its mods/ folder after sf64.o2r, and a later file replaces an earlier file of the same
name (libultraship ArchiveManager::AddArchive). So no game file changes: the swap is one file, mods/ship-swap.o2r, and
--remove deletes it. Nothing is read from the internet and no game data is written into the tool.

The ship is either one already in sf64.o2r (--ship NAME) or your own model in the mod format (--model FILE):
- The mod format is the game's own resource format: one file per resource, named by its game path, in an .o2r / .otr /
  .zip archive or in a folder of files. A ship model is one display list (F3DEX: the binary form Torch writes, or the
  XML text form: <DisplayList Version="0"> ... </DisplayList>) with its vertex lists (binary, or XML text:
  <Vertex Version="0"> ... </Vertex>), and the textures, light sets and matrices its display lists name. --model
  takes that archive or folder: it uses the only display list in it, or the one named with --model-dl. An XML display
  list names its resources by file path (LoadVertices, SetTextureImage, CallDisplayList, Matrix Path="..."); a path is
  looked up in the model archive first, then in sf64.o2r. Texture and light set references must name entries in the
  model archive or in sf64.o2r; display lists the model calls are copied into the mod archive.
- --model also takes a model file: a Wavefront .obj (with vt texture coordinates, usemtl and an mtllib MTL for Kd and
  map_Kd PNG), a glTF 2.0 .gltf (its .bin and PNG pictures next to it, or data URIs) or a .glb. Its triangles, UVs
  and vertex colours become one binary display list and vertex lists under shipswap_model/*, with the longest side of
  the mesh 100 game units; each PNG becomes an OTEX version 1 texture the game uploads as RGBA32 pixels, bound by
  the display list with the F3DEX tile commands, and a group without a texture gets a white 4x4 texture. PNG sides
  must be powers of two, from 1 to 1024.
- --slot picks what the model takes the place of: arwing (default), wingmen (Bill's and Katt's ships), landmaster,
  bluemarine, the enemy ships (venom-fighter, venom-fighter2, venom-fighter3, attacker, attacker2, attacker3,
  starwolf, starwolf-upgraded) or the bosses drawn from one display list (boss-crusher, the Meteo Crusher;
  boss-katina-base; boss-fortuna-base; boss-bolse-base). The model's list goes to the slot's draw entry (both
  wingman lists are copies, each with its own marker); the slot's other lists are emptied to a marker and an end
  (the Arwing's wings, guns and damaged-wing lists, the Landmaster's cannon, the Blue Marine's four fins, the Katina
  base's destroyed list, the Fortuna base's second list aFoBaseDL1, the Bolse base's six pieces D_BO_600BF30) and the
  Arwing's entries are not touched for the other slots. Outside the arwing slot the model's vertices are not turned
  into the Arwing pose. --ship is only for the arwing slot; --list names every slot and whether sf64.o2r has it.
- XML lists: LoadVertices, SetTextureImage, LoadTextureBlock (a texture path, as SetTextureImage), CallDisplayList,
  Matrix, Triangle1, Triangles2 and EndDisplayList are acted on; LightColor is checked (N 1 to 8, a number in Col)
  and kept; the other elements the game's XML reader knows stay as they are; an element it does not know stays and
  the run prints a note; a model entry nothing uses is named in a note; CullDisplayList is refused with one line.
- The model is built nose +Z, up +Y, x right, as the ships of the game are. --scale (default 1.0) and --offset x,y,z
  (default 0,0,0) place it, or --auto-fit does: it scales the model so its width fills the 96 units of the Arwing
  body list and its length the 133 units, and centres it where the Arwing body box sits (x=0, y=5, z=4.5). --info
  prints the model's box, the placement that would be used and every referenced resource, and writes nothing.
- --preview FILE writes a PNG picture of the placed model (blue) and the Arwing body box (green): left the side view
  (z right, y up), right the top view (z right, x down), the same scale in both. The model's triangles (G_TRI1 0xBF,
  G_TRI2 0xB1) are filled; a model without triangles shows its vertices as dots. With --info it draws the picture and
  still does not write the mod archive.
- Display lists called by the model's display list are copied too, under ast_arwing/shipswap_* names, with their
  calls renamed: G_DL_OTR_HASH in a binary list, CallDisplayList Path="..." in an XML list. Modelview matrix commands
  (G_MTX_OTR: push, load, multiply; pop commands too; Matrix Path="..." elements in an XML list) are applied in order
  to every vertex load that follows and then replaced by no-ops (removed from an XML list), so the game draws the
  flat vertices. A matrix entry must be 16 floats (128 bytes with its header), as Starship's build reads them. An XML
  list stays XML: its Path attributes are renamed, its Matrix elements are removed, and a list with no
  EndDisplayList element gets one at the end. An XML vertex list is written as a binary vertex list.

What the file holds (the chosen model's parts, plus copies of the Arwing entries changed):
- ast_arwing/aAwBodyDL: the Arwing body's display list, with the chosen model's commands in its place. Texture, light
  and colour commands are kept as they are. For --model, the model's textures and light sets are copied into the mod
  archive under the model's own names. The vertex resources are new copies under ast_arwing/shipswap_*, with every
  vertex moved and scaled so the model sits where the Arwing body sat: the Arwing body pose turns the model -90
  degrees about X, then -90 about Z, and its root sits 62 units back; that inverse, the display list's matrices, and
  the scale and offset are done here, on the vertices.
- ast_arwing/D_arwing_3016610_limb_N: every limb of the Arwing skeleton that drew a part of the Arwing (wings, flaps,
  laser guns) keeps its place in the tree but gets no display list, so only the chosen model draws. The two damaged-
  wing lists the game draws by name are emptied (end display list only).
- The look is display-only, like ship colours: it is not part of the game state or the co-op state hash, and each PC
  in a session can use its own file.

Only models that draw straight from their own display list graph can be put in place: a branch display list call, a
projection matrix, a pop of a matrix the model did not push, a segmented address (>0x...), and a binary display list
that names a resource by file path (a binary list cannot hold a path: give the list as XML text or export it with
hashes) are refused with one line. --list names the built-in ships that were looked at and found to fit those rules.

Exit code 0, or 2 with one line on stderr saying what is wrong. A file made by this tool is the same on every run.
"""
import argparse
import base64
import json
import math
import struct
import sys
import urllib.parse
import xml.etree.ElementTree as ET
import zipfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ARCHIVE_NAME = "sf64.o2r"
ARCHIVE_FOLDERS = ("build-cmake", "build/x64", ".")
MOD_FILE = "ship-swap.o2r"

BODY_DL = "ast_arwing/aAwBodyDL"
SKELETON = "ast_arwing/D_arwing_3016610"
BROKEN = ("ast_arwing/aAwLeftWingBrokenDL", "ast_arwing/aAwRightWingBrokenDL")

DL_TYPE = 0x4F444C54  # ODLT
VTX_TYPE = 0x4F565458  # OVTX
SKEL_TYPE = 0x534B454C  # SKEL
LIMB_TYPE = 0x4C494D42  # LIMB
MTX_TYPE = 0x4F4D5458  # OMTX
OTEX_TYPE = 0x4F544558  # OTEX
TEX_FLAG_LOAD_AS_IMG = 1 << 1  # the game uploads ImageData as width x height RGBA32 pixels (Texture.h)
HEADER_SIZE = 0x40
EXPANDED = {0x20, 0x31, 0x32, 0x33, 0x35, 0x36, 0x42}
OP_TEX = 0x20  # G_SETTIMG_OTR_HASH: hash of a texture resource
OP_VERTEX = 0x32
OP_MARKER = 0x33
OP_DL_CALL = 0x31
OP_BRANCH_Z = 0x35
OP_MTX = 0x36
OP_MOVEMEM = 0x42  # G_MOVEMEM_OTR: hash of a light set
OP_ENDDL = 0xB8
OP_POPMTX = 0xBD  # F3DEX G_POPMTX: pop one modelview matrix
OP_NOOP = 0xC0  # F3DEX G_NOOP
OP_TRI1 = 0xBF  # F3DEX G_TRI1 (G_IMMFIRST - 0): one triangle, vertex buffer offsets/2 in w1 bits 1..23
OP_TRI2 = 0xB1  # F3DEX G_TRI2 (G_IMMFIRST - 14): two triangles, offsets/2 in w0 bits 1..23 and in w1 bits 1..23
# OTR commands that name a resource by file path (no hash to follow): a model in that form cannot be copied.
FILEPATH_OPS = {0x24: "a vertex list", 0x25: "a texture", 0x27: "a display list", 0x29: "a matrix"}
# G_MTX parameter bits and G_DL bits (gbi.h, F3DEX, not F3DEX2); the game reads them from w0 bits 16 to 23.
MTX_PROJECTION = 0x01
MTX_LOAD = 0x02
MTX_PUSH = 0x04
DL_NOPUSH = 0x01
# XML display list Matrix element Param names (libultraship's XML DisplayList reader: one flag per element).
XML_MTX_PARAMS = {"G_MTX_PUSH": MTX_PUSH, "G_MTX_NOPUSH": 0, "G_MTX_LOAD": MTX_LOAD, "G_MTX_MUL": 0,
                  "G_MTX_MODELVIEW": 0, "G_MTX_PROJECTION": MTX_PROJECTION}
# XML display list elements the game's XML reader (libultraship DisplayListFactory.cpp) turns into a command and the
# tool keeps as they are (no resource and no matrix). LightColor is checked before this set (light number 1 to 8).
XML_KEPT_ELEMENTS = {
    "PipeSync", "Texture", "SetPrimColor", "SetPrimDepth", "SetFillColor", "SetFogColor", "SetBlendColor",
    "SetEnvColor", "Grayscale", "SetGrayscaleColor", "SetDepthSource", "SetAlphaCompare", "SetAlphaDither",
    "SetColorDither", "SetCombineKey", "SetTextureFilter", "SetTextureLOD", "SetTextureDetail",
    "SetTexturePersp", "PerspNormalize", "FogPosition", "FogFactor", "NumLites", "Segment", "SetCycleType",
    "PipelineMode", "TileSync", "LoadTile", "SetTextureLUT", "LoadTLUTCmd", "SetCombineLERP", "LoadSync",
    "LoadBlock", "SetTile", "SetTileSize", "SetOtherMode", "ClipRatio", "ClearGeometryMode", "SetGeometryMode",
    "SetRenderMode", "LightColor",
}
# The game's XML reader turns an element it does not know into a pipe sync; the tool keeps such elements and says so.
MAX_MATRIX_STACK = 11  # the interpreter's modelview stack holds 11 matrices, the game's limb matrix is the bottom one
# The Arwing skeleton's body pose (Animation_GetFrameData of the three Arwing anims, frame 0, and the skeleton):
# root limb translate z=-62 and rotate X=-90 degrees, body limb rotate Z=-90 degrees.
ROOT_BACK = 62.0
# The player Arwing's body list in ship space (x right, y up, z forward), from its own vertices: 96 wide, 133 long.
ARWING_BOX = ((-48.0, -14.0, -62.0), (48.0, 24.0, 71.0))
ARWING_CENTER = (0.0, 5.0, 4.5)
# Slots a model can take the place of. "bodies": the display list to replace, then more entries that draw the same
# ship (a copy with its own marker); "skeleton": the skeleton whose other drawing limbs are hidden (None when the
# ship is drawn straight from its display list); "empty": display lists the game draws that are emptied (end only);
# "box" and "center": the target body in the slot's model space for --auto-fit and --preview; "pose": "arwing"
# bakes the Arwing body pose, "none" keeps the model's own coordinates; "prefix": copied vertex list names.
SLOTS = {
    "arwing": {
        "title": "the Arwing", "fit": "the Arwing body", "bodies": (BODY_DL,), "skeleton": SKELETON, "empty": BROKEN,
        "box": ARWING_BOX, "center": ARWING_CENTER, "pose": "arwing", "prefix": "ast_arwing/shipswap_",
    },
    "wingmen": {
        "title": "the wingmen's ships (Bill and Katt)", "fit": "the wingmen's ships",
        "bodies": ("ast_allies/aBillShipDL", "ast_allies/aKattShipDL"), "skeleton": None, "empty": (),
        "box": ((-84.0, -39.0, -80.0), (84.0, 39.0, 77.0)), "center": (0.0, 0.0, -1.5), "pose": "none",
        "prefix": "ast_allies/shipswap_",
    },
    "landmaster": {
        "title": "the Landmaster", "fit": "the Landmaster", "bodies": ("ast_landmaster/aLandmasterModelDL",),
        "skeleton": None,
        "empty": ("ast_landmaster/aLandmasterCanonDL",),
        "box": ((-52.0, 0.0, -65.0), (52.0, 58.0, 66.0)), "center": (0.0, 29.0, 0.5), "pose": "none",
        "prefix": "ast_landmaster/shipswap_",
    },
    "bluemarine": {
        "title": "the Blue Marine", "fit": "the Blue Marine", "bodies": ("ast_blue_marine/D_blue_marine_3000C70",),
        "skeleton": None,
        "empty": ("ast_blue_marine/D_blue_marine_3006DE0", "ast_blue_marine/D_blue_marine_3006C70",
                  "ast_blue_marine/D_blue_marine_3000AF0", "ast_blue_marine/D_blue_marine_3006AF0"),
        "box": ((-19.0, -30.0, -78.0), (19.0, 26.0, 61.0)), "center": (0.0, -2.0, -8.5), "pose": "none",
        "prefix": "ast_blue_marine/shipswap_",
    },
    # Enemy ships and the bosses drawn from one display list: the body is replaced in its own space (pose none), its
    # other draw lists are emptied, and the box is the body's own vertex box.
    "venom-fighter": {
        "title": "Venom Fighter 1", "fit": "the Venom Fighter", "bodies": ("ast_enmy_planet/aVenomFighter1DL",),
        "skeleton": None, "empty": (),
        "box": ((-85.0, -20.0, -55.0), (85.0, 10.0, 72.0)), "center": (0.0, -5.0, 8.5), "pose": "none",
        "prefix": "ast_enmy_planet/shipswap_",
    },
    "venom-fighter2": {
        "title": "Venom Fighter 2", "fit": "Venom Fighter 2", "bodies": ("ast_enmy_planet/aVenomFighter2DL",),
        "skeleton": None, "empty": (),
        "box": ((-52.0, -38.0, -44.0), (52.0, 52.0, 93.0)), "center": (0.0, 7.0, 24.5), "pose": "none",
        "prefix": "ast_enmy_planet/shipswap_",
    },
    "venom-fighter3": {
        "title": "Venom Fighter 3", "fit": "Venom Fighter 3", "bodies": ("ast_enmy_space/aVenomFighter3DL",),
        "skeleton": None, "empty": (),
        "box": ((-70.0, -76.0, -13.0), (70.0, 119.0, 74.0)), "center": (0.0, 21.5, 30.5), "pose": "none",
        "prefix": "ast_enmy_space/shipswap_",
    },
    "attacker": {
        "title": "Attacker 1", "fit": "Attacker 1", "bodies": ("ast_enmy_space/aAttacker1DL",),
        "skeleton": None, "empty": (),
        "box": ((-72.0, -34.0, -118.0), (72.0, 34.0, 67.0)), "center": (0.0, 0.0, -25.5), "pose": "none",
        "prefix": "ast_enmy_space/shipswap_",
    },
    "attacker2": {
        "title": "Attacker 2", "fit": "Attacker 2", "bodies": ("ast_enmy_space/aAttacker2DL",),
        "skeleton": None, "empty": (),
        "box": ((-133.0, -115.0, -73.0), (129.0, 76.0, 73.0)), "center": (-2.0, -19.5, 0.0), "pose": "none",
        "prefix": "ast_enmy_space/shipswap_",
    },
    "attacker3": {
        "title": "Attacker 3", "fit": "Attacker 3", "bodies": ("ast_enmy_space/aAttacker3DL",),
        "skeleton": None, "empty": (),
        "box": ((-110.0, -39.0, -86.0), (110.0, 53.0, 42.0)), "center": (0.0, 7.0, -22.0), "pose": "none",
        "prefix": "ast_enmy_space/shipswap_",
    },
    "starwolf": {
        "title": "Star Wolf's standard Wolfen", "fit": "Star Wolf's standard Wolfen",
        "bodies": ("ast_star_wolf/aStarWolfStandardShipDL",), "skeleton": None, "empty": (),
        "box": ((-63.0, -41.0, -82.0), (63.0, 35.0, 62.0)), "center": (0.0, -3.0, -10.0), "pose": "none",
        "prefix": "ast_star_wolf/shipswap_",
    },
    "starwolf-upgraded": {
        "title": "Star Wolf's upgraded Wolfen (Venom 2)", "fit": "Star Wolf's upgraded Wolfen",
        "bodies": ("ast_star_wolf/aStarWolfUpgradedShipDL",), "skeleton": None, "empty": (),
        "box": ((-109.0, -56.0, -108.0), (109.0, 53.0, 80.0)), "center": (0.0, -1.5, -14.0), "pose": "none",
        "prefix": "ast_star_wolf/shipswap_",
    },
    "boss-crusher": {
        "title": "the Meteo Crusher (Meteo boss)", "fit": "the Meteo Crusher",
        "bodies": ("ast_meteo/aMeCrusherDL",), "skeleton": None, "empty": (),
        "box": ((-1284.0, -823.0, -1514.0), (1284.0, 823.0, 682.0)), "center": (0.0, 0.0, -416.0), "pose": "none",
        "prefix": "ast_meteo/shipswap_",
    },
    "boss-katina-base": {
        "title": "the Katina Frontline Base (Katina boss)", "fit": "the Katina Frontline Base",
        "bodies": ("ast_katina/aKaFLBaseDL",), "skeleton": None, "empty": ("ast_katina/aKaFLBaseDestroyedDL",),
        "box": ((-2965.0, -16.0, -2965.0), (2965.0, 544.0, 2965.0)), "center": (0.0, 264.0, 0.0), "pose": "none",
        "prefix": "ast_katina/shipswap_",
    },
    "boss-fortuna-base": {
        "title": "the Fortuna Base (Fortuna boss)", "fit": "the Fortuna Base",
        "bodies": ("ast_fortuna/aFoBaseDL2",), "skeleton": None, "empty": ("ast_fortuna/aFoBaseDL1",),
        "box": ((-1308.0, 0.0, -1460.0), (1310.0, 666.0, 807.0)), "center": (1.0, 333.0, -326.5), "pose": "none",
        "prefix": "ast_fortuna/shipswap_",
    },
    "boss-bolse-base": {
        "title": "the Bolse Base (Bolse boss)", "fit": "the Bolse Base",
        "bodies": ("ast_bolse/D_BO_6002020",), "skeleton": None, "empty": ("ast_bolse/D_BO_600BF30",),
        "box": ((-1554.0, -2.0, -1401.0), (1554.0, 590.0, 1401.0)), "center": (0.0, 294.0, 0.0), "pose": "none",
        "prefix": "ast_bolse/shipswap_",
    },
}

# name: (display list in sf64.o2r, what it is, scale, (x, y, z) offset in the ship's space: x right, y up, z forward)
# The offset and scale keep the model where the Arwing body was: the body box spans z -62..71 (133 long, 96 wide).
SHIPS = {
    "starwolf": ("ast_star_wolf/aStarWolfStandardShipDL", "Star Wolf's standard Wolfen", 0.80, (0.0, 6.0, 12.0)),
    "starwolf-upgraded": ("ast_star_wolf/aStarWolfUpgradedShipDL", "Star Wolf's upgraded Wolfen (Venom 2)", 0.62, (0.0, 5.0, 10.0)),
    "venom-fighter": ("ast_enmy_planet/aVenomFighter1DL", "Venom Fighter, the common enemy", 0.80, (0.0, 3.0, 4.0)),
    "venom-fighter2": ("ast_enmy_planet/aVenomFighter2DL", "Venom Fighter, second shape", 0.80, (0.0, 0.0, 6.0)),
    "attacker": ("ast_enmy_space/aAttacker1DL", "Attacker (Sector X / Sector Y)", 0.75, (0.0, 0.0, 20.0)),
    "bill": ("ast_allies/aBillShipDL", "Bill's ship", 0.80, (0.0, 3.0, 4.0)),
    "katt": ("ast_allies/aKattShipDL", "Katt's ship", 0.95, (0.0, 3.0, 6.0)),
    "versus-arwing": ("ast_versus/D_versus_300EE80", "the Arwing of Versus mode, as one model", 0.85, (0.0, 0.0, -4.0)),
}

IDENTITY = ((1.0, 0.0, 0.0, 0.0), (0.0, 1.0, 0.0, 0.0), (0.0, 0.0, 1.0, 0.0), (0.0, 0.0, 0.0, 1.0))


class SwapError(Exception):
    pass


def crc64_table():
    table = []
    for byte in range(256):
        crc = byte << 56
        for _ in range(8):
            crc = ((crc << 1) ^ 0x42F0E1EBA9EA3693 if crc >> 63 else crc << 1) & ((1 << 64) - 1)
        table.append(crc)
    return table


CRC64_TABLE = crc64_table()


def crc64(text):
    """CRC64 of an entry name, as libultraship and Torch hash archive paths."""
    crc = (1 << 64) - 1
    for byte in text.encode("utf-8"):
        crc = CRC64_TABLE[((crc >> 56) ^ byte) & 0xFF] ^ ((crc << 8) & ((1 << 64) - 1))
    return crc


def resource_type(data):
    return struct.unpack_from("<I", data, 4)[0] if len(data) >= 8 else None


def mat_mul(a, b):
    """Standard 4x4 product a*b (row vectors: p * (a*b) = (p*a) * b)."""
    return tuple(tuple(sum(a[i][k] * b[k][j] for k in range(4)) for j in range(4)) for i in range(4))


def mat_key(m):
    return tuple(tuple(round(v, 5) + 0.0 for v in row) for row in m)


def is_identity(m):
    return mat_key(m) == mat_key(IDENTITY)


def read_matrix(data, name):
    """A 4x4 row-vector matrix: 16 floats (128 bytes with its header), as Starship's GBI_FLOATS build reads them."""
    if resource_type(data) != MTX_TYPE:
        raise SwapError(f"{name} is not a matrix")
    body = data[HEADER_SIZE:]
    if len(body) < 64:
        raise SwapError(f"{name} is not a 128-byte float matrix ({len(data)} bytes with its header); "
                        "export matrices as 16 floats")
    values = struct.unpack_from("<16f", body, 0)
    if not all(math.isfinite(v) for v in values):
        raise SwapError(f"{name} holds a matrix value that is not a finite number")
    return tuple(tuple(values[i * 4:(i + 1) * 4]) for i in range(4))


def resource_header(kind, version=0):
    """A resource header as the binary factories read it: little endian, not custom, type, version, asset id."""
    out = bytearray(HEADER_SIZE)
    struct.pack_into("<I", out, 4, kind)
    struct.pack_into("<I", out, 8, version)
    struct.pack_into("<Q", out, 12, 0xDEADBEEFDEADBEEF)
    return bytes(out)


def xml_root(data, name):
    """Root Element of an entry that is XML text (the game reads any entry that starts with '<' as XML), else None."""
    text = data.lstrip(b" \t\r\n")
    if not text.startswith(b"<"):
        return None
    text = text.split(b"\x00", 1)[0]
    if text.startswith(b"\xef\xbb\xbf"):
        text = text[3:]
    try:
        return ET.fromstring(text)
    except (ET.ParseError, ValueError) as error:
        raise SwapError(f"{name} is XML but not well formed: {error}")


def xml_int(element, attr):
    """An XML attribute as an integer, 0 when missing (as tinyxml2's IntAttribute)."""
    try:
        return int(element.get(attr, ""))
    except ValueError:
        return 0


def parse_xml_display_list(data, name):
    """Commands an XML display list (libultraship's XML DisplayList reader; resources named by file path) holds.

    "root": the XML root Element; "commands": (kind, arg, element) in document order, where kind is "vtx"
    ((path, count, first slot, vertex offset)), "ref" ((path,)), "call" ((path, flags)), "mtx" ((path, flags)) or
    "tri" ((slot, slot, slot)); "has_end": whether the list has an EndDisplayList element; "unknown": names of
    elements the game's XML reader does not know (it turns them into a pipe sync; the tool keeps them and says so).
    """
    root = xml_root(data, name)
    if root is None or root.tag != "DisplayList":
        raise SwapError(f"{name} is not a display list")
    if xml_int(root, "Version") != 0:
        raise SwapError(f"{name} is display list XML version {root.get('Version')}; the game reads version 0")
    commands, has_end, unknown = [], False, []
    for child in list(root):
        tag = child.tag
        if tag == "EndDisplayList":
            has_end = True
            break
        if tag == "LoadVertices":
            commands.append(("vtx", (child.get("Path") or "", xml_int(child, "Count"),
                                     xml_int(child, "VertexBufferIndex"), xml_int(child, "VertexOffset")), child))
        elif tag in ("SetTextureImage", "LoadTextureBlock"):
            commands.append(("ref", (child.get("Path") or "", OP_TEX), child))
        elif tag == "CallDisplayList":
            commands.append(("call", (child.get("Path") or "", 0), child))
        elif tag == "JumpToDisplayList":
            commands.append(("call", (child.get("Path") or "", DL_NOPUSH), child))
        elif tag == "Matrix":
            commands.append(("mtx", (child.get("Path") or "", XML_MTX_PARAMS.get(child.get("Param") or "", 0)),
                             child))
        elif tag == "Triangle1":
            commands.append(("tri", (xml_int(child, "V00"), xml_int(child, "V01"), xml_int(child, "V02")), child))
        elif tag == "Triangles2":
            commands.append(("tri", (xml_int(child, "V00"), xml_int(child, "V01"), xml_int(child, "V02")), child))
            commands.append(("tri", (xml_int(child, "V10"), xml_int(child, "V11"), xml_int(child, "V12")), child))
        elif tag == "LightColor":
            number = xml_int(child, "N")
            if not 1 <= number <= 8:
                raise SwapError(f"{name} has a LightColor element with N={child.get('N')}; the game reads light "
                                "numbers 1 to 8")
            try:
                int(child.get("Col") or "", 0)
            except ValueError:
                raise SwapError(f"{name} has a LightColor element without a number in Col")
        elif tag == "CullDisplayList":
            raise SwapError(f"{name} uses CullDisplayList; this tool does not copy it")
        elif tag in XML_KEPT_ELEMENTS:
            continue
        else:
            if tag not in unknown:
                unknown.append(tag)
    return {"root": root, "commands": commands, "has_end": has_end, "unknown": unknown}


def is_display_list(data):
    """Whether an entry is a binary display list, or XML text whose root element is DisplayList."""
    if resource_type(data) == DL_TYPE:
        return True
    try:
        root = xml_root(data, "")
    except SwapError:
        return False
    return root is not None and root.tag == "DisplayList"


def parse_display_list(data, name):
    """Commands a binary display list (tools/Torch DListBinaryExporter) holds, with where each hash sits.

    "vertices": (offset, hash, w0) for each vertex load (hash of a vertex list; w0 holds the count and first slot);
    "refs": (offset, hash, opcode) for each texture (0x20) or light set (0x42); "calls": (offset, hash, flags) for each
    display list call (0x31); "matrices": (offset of the hash words, hash, flags) for each matrix command (0x36);
    "pops": offsets of matrix pop commands; "triangles": (offset, slot, slot, slot) for each triangle (G_TRI1 0xBF,
    G_TRI2 0xB1; the two triangles of a G_TRI2 share the offset); "marker": offset of the hash words that name the
    entry; "end": (w0, w1); "prefix": header and GBI byte.
    """
    if resource_type(data) != DL_TYPE:
        raise SwapError(f"{name} is not a display list")
    if len(data) < 0x50 or data[0x40] != 0x02:
        raise SwapError(f"{name} is not an F3DEX display list this tool knows (GBI {data[0x40] if len(data) > 0x40 else '?'})")
    pos = 0x48  # header, GBI version byte, padding to 8
    vertices, refs, calls, matrices, pops, triangles = [], [], [], [], [], []
    marker, end = None, None
    while pos + 8 <= len(data):
        at = pos
        w0, w1 = struct.unpack_from("<II", data, pos)
        pos += 8
        opcode = w0 >> 24
        if opcode in FILEPATH_OPS:
            raise SwapError(f"{name} names {FILEPATH_OPS[opcode]} by file path (opcode {opcode:#04x}); a binary list "
                            "cannot hold a path: give the list as XML text, or export it with hashes")
        if opcode in EXPANDED:
            if pos + 8 > len(data):
                raise SwapError(f"{name} ends in the middle of a command")
            w2, w3 = struct.unpack_from("<II", data, pos)
            pos += 8
            ref = (w2 << 32) | w3
            flags = (w0 >> 16) & 0xFF
            if opcode == OP_VERTEX:
                vertices.append((pos - 8, ref, w0))
            elif opcode in (OP_TEX, OP_MOVEMEM):
                refs.append((pos - 8, ref, opcode))
            elif opcode == OP_MARKER:
                marker = pos - 8
            elif opcode == OP_DL_CALL:
                calls.append((pos - 8, ref, flags))
            elif opcode == OP_MTX:
                matrices.append((pos - 8, ref, flags))
            elif opcode == OP_BRANCH_Z:
                raise SwapError(f"{name} uses the branch-Z command (0x35); this tool does not copy it")
        elif opcode == OP_POPMTX:
            pops.append(at)
        elif opcode == OP_TRI1:
            triangles.append((at, (w1 >> 17) & 0x7F, (w1 >> 9) & 0x7F, (w1 >> 1) & 0x7F))
        elif opcode == OP_TRI2:
            triangles.append((at, (w0 >> 17) & 0x7F, (w0 >> 9) & 0x7F, (w0 >> 1) & 0x7F))
            triangles.append((at, (w1 >> 17) & 0x7F, (w1 >> 9) & 0x7F, (w1 >> 1) & 0x7F))
        elif opcode == OP_ENDDL:
            end = (w0, w1)
            break
    if end is None or marker is None:
        raise SwapError(f"{name} has no end command or no marker")
    return {"prefix": data[:0x48], "vertices": vertices, "refs": refs, "calls": calls, "matrices": matrices,
            "pops": pops, "triangles": triangles, "marker": marker, "end": end, "length": len(data)}


def vertex_records(data, name):
    """(header, vertices) of a vertex list: the header and (x, y, z, flag, s, t, r, g, b, a) per vertex.

    A binary vertex list keeps its header; an XML vertex list (<Vertex Version="0"> with one <Vtx X= Y= Z= S= T=
    R= G= B= A=/> element per vertex, flag 0) gets a new binary header, as the game reads it too.
    """
    root = xml_root(data, name)
    if root is not None:
        if root.tag != "Vertex":
            raise SwapError(f"{name} is not a vertex list (XML <{root.tag}>)")
        if xml_int(root, "Version") != 0:
            raise SwapError(f"{name} is vertex XML version {root.get('Version')}; the game reads version 0")
        records = []
        for child in root:
            if child.tag == "Vtx":
                records.append((xml_int(child, "X"), xml_int(child, "Y"), xml_int(child, "Z"), 0,
                                xml_int(child, "S"), xml_int(child, "T"), xml_int(child, "R"),
                                xml_int(child, "G"), xml_int(child, "B"), xml_int(child, "A")))
        return resource_header(VTX_TYPE), records
    if resource_type(data) != VTX_TYPE:
        raise SwapError(f"{name} is not a vertex list")
    count = struct.unpack_from("<I", data, HEADER_SIZE)[0]
    if len(data) < HEADER_SIZE + 4 + count * 16:
        raise SwapError(f"{name} is shorter than its {count} vertices")
    records = [struct.unpack_from("<hhhHhhBBBB", data, HEADER_SIZE + 4 + i * 16) for i in range(count)]
    return data[:HEADER_SIZE], records


def vertex_points(data, name):
    """(x, y, z) of every vertex in a vertex list."""
    return [record[:3] for record in vertex_records(data, name)[1]]


def moved_vertices(data, scale, offset, name, matrix=IDENTITY, pose="arwing"):
    """The vertex list moved into the place of the slot's body model: the list's matrix, then scale and offset.

    pose "arwing" then turns the ship-space point into the Arwing's model space (x forward, y across, z up) with its
    root 62 units back; pose "none" leaves it in the target's own space (Landmaster, Blue Marine, wingmen ships).
    """
    header_data, records = vertex_records(data, name)
    out = bytearray(header_data)
    out += struct.pack("<I", len(records))
    ox, oy, oz = offset
    m = matrix
    for x, y, z, flag, tc0, tc1, r, g, b, a in records:
        # The model's own matrix first (row vector: p * matrix), then the placement in ship space (x right, y up,
        # z forward), then the target's model space.
        mx = x * m[0][0] + y * m[1][0] + z * m[2][0] + m[3][0]
        my = x * m[0][1] + y * m[1][1] + z * m[2][1] + m[3][1]
        mz = x * m[0][2] + y * m[1][2] + z * m[2][2] + m[3][2]
        sx, sy, sz = mx * scale + ox, my * scale + oy, mz * scale + oz
        if pose == "arwing":
            nx, ny, nz = sz + ROOT_BACK, sx, sy
        else:
            nx, ny, nz = sx, sy, sz
        if max(abs(nx), abs(ny), abs(nz)) > 32767:
            raise SwapError(f"{name}: scale {scale} with offset {offset} puts a vertex past the 16-bit range")
        if not (-32768 <= tc0 <= 32767 and -32768 <= tc1 <= 32767 and 0 <= flag <= 65535
                and all(0 <= c <= 255 for c in (r, g, b, a))):
            raise SwapError(f"{name}: a texture coordinate, colour or flag is out of range for a vertex")
        out += struct.pack("<hhhHhhBBBB", round(nx), round(ny), round(nz), flag, tc0, tc1, r, g, b, a)
    return bytes(out)


def empty_display_list(template, own_name):
    """A display list that draws nothing and ends: the marker named for its entry, then the template's end command."""
    end0, end1 = template["end"]
    own = crc64(own_name)
    body = struct.pack("<IIII", OP_MARKER << 24, 0xBEEFBEEF, own >> 32, own & 0xFFFFFFFF)
    body += struct.pack("<II", end0, end1)
    return template["prefix"] + body


def read_model(path):
    """{entry name: bytes} of a model: an .o2r/.otr/.zip archive, a folder of files by game path, or an .obj/.gltf/.glb
    model file (its triangles, UVs, colours and PNG textures become those entries)."""
    path = Path(path)
    if path.is_dir():
        entries = {file.relative_to(path).as_posix(): file.read_bytes()
                   for file in sorted(path.rglob("*")) if file.is_file()}
        if not entries:
            raise SwapError(f"the folder {path} is empty")
        return entries
    if not path.is_file():
        raise SwapError(f"no file or folder at {path}")
    suffix = path.suffix.lower()
    if suffix == ".obj":
        return read_obj_model(path)
    if suffix in (".gltf", ".glb"):
        return read_gltf_model(path)
    if zipfile.is_zipfile(path):
        entries = {}
        with zipfile.ZipFile(path, "r") as archive:
            for info in archive.infolist():
                if not info.is_dir():
                    entries[info.filename] = archive.read(info)
        if not entries:
            raise SwapError(f"the archive {path} is empty")
        return entries
    raise SwapError(f"{path} is not a model in the mod format: give an .o2r, .otr or .zip archive, a folder with "
                    "one file per resource named by its game path (e.g. myship/ship_dl, myship/ship_vtx, "
                    "myship/ship_tex), or an .obj, .gltf or .glb model file")


def model_display_list(entries, given):
    """The name of the display list to use from a model: the one given, or the only one the model has."""
    display_lists = sorted(name for name, data in entries.items() if is_display_list(data))
    if given:
        if given not in entries:
            near = [name for name in entries if name.lower() == given.lower()]
            if not near:
                raise SwapError(f"the model has no entry named {given}; it has: {', '.join(sorted(entries))}")
            given = near[0]
        if given not in display_lists:
            raise SwapError(f"{given} in the model is not a display list")
        return given
    if len(display_lists) == 1:
        return display_lists[0]
    if not display_lists:
        raise SwapError(f"the model has no display list; it has: {', '.join(sorted(entries))}")
    raise SwapError(f"the model has {len(display_lists)} display lists; pick one with --model-dl: "
                    f"{', '.join(display_lists)}")


def slot_resources(archive, by_hash, resources, spec, report_only=False):
    """Hide the target's own parts (skeleton limbs with no display list) and empty the lists the slot names;
    returns the hidden limb numbers. A slot's files are read only where the slot has them (a made-up archive)."""
    hidden = []
    for name in spec["bodies"]:
        if name not in archive.namelist():
            raise SwapError(f"{name} is not in this sf64.o2r; is it a full US 1.0/1.1 archive?")
    skeleton_name = spec["skeleton"]
    if skeleton_name is not None:
        skeleton = archive.read(skeleton_name)
        if resource_type(skeleton) != SKEL_TYPE:
            raise SwapError(f"{skeleton_name} is not a skeleton")
        body_dl = spec["bodies"][0]
        limb_count = struct.unpack_from("<I", skeleton, HEADER_SIZE)[0]
        body_limbs = 0
        for i in range(limb_count):
            limb_hash = struct.unpack_from("<Q", skeleton, HEADER_SIZE + 4 + i * 8)[0]
            limb_name = by_hash.get(limb_hash)
            if limb_name is None:
                raise SwapError(f"{skeleton_name} names a limb this sf64.o2r does not have")
            raw = bytearray(archive.read(limb_name))
            if resource_type(raw) != LIMB_TYPE:
                raise SwapError(f"{limb_name} is not a limb")
            dlist = struct.unpack_from("<Q", raw, HEADER_SIZE)[0]
            if dlist == crc64(body_dl):
                body_limbs += 1
            elif dlist != 0:
                struct.pack_into("<Q", raw, HEADER_SIZE, 0)
                resources[limb_name] = bytes(raw)
                hidden.append(limb_name.rsplit("_", 1)[-1])
        if body_limbs != 1:
            raise SwapError(f"{skeleton_name} has {body_limbs} limbs that draw {body_dl}, expected 1")

    for name in spec["empty"]:
        if name not in archive.namelist():
            raise SwapError(f"{name} is not in this sf64.o2r; is it a full US 1.0/1.1 archive?")
        resources[name] = empty_display_list(parse_display_list(archive.read(name), name), name)
    return hidden


def auto_fit_placement(box, target_box=None, target_center=None):
    """(scale, offset) so the model's width and length fill the target body box and its centre matches the centre.

    The default target is the Arwing body box.
    """
    target_box = ARWING_BOX if target_box is None else target_box
    target_center = ARWING_CENTER if target_center is None else target_center
    (x0, y0, z0), (x1, y1, z1) = box
    width, length = x1 - x0, z1 - z0
    if width < 1e-6 or length < 1e-6:
        raise SwapError("the model is flat (no width or no length); --auto-fit cannot place it")
    target_w = target_box[1][0] - target_box[0][0]
    target_l = target_box[1][2] - target_box[0][2]
    scale = round(min(target_w / width, target_l / length), 4)
    if scale <= 0.0:
        raise SwapError("the model is too large to fit; --auto-fit cannot place it")
    cx, cy, cz = (x0 + x1) / 2.0, (y0 + y1) / 2.0, (z0 + z1) / 2.0
    offset = (round(target_center[0] - scale * cx, 2), round(target_center[1] - scale * cy, 2),
              round(target_center[2] - scale * cz, 2))
    return scale, offset


def swap_name(source, names, taken, prefix="ast_arwing/shipswap_"):
    """A new entry name under the slot's shipswap_* prefix for a model resource: never shadows an sf64.o2r entry."""
    base = prefix + source.replace("/", "_")
    if base in names:
        raise SwapError(f"{base} is already in this sf64.o2r; refusing to shadow it")
    name, n = base, 2
    while name in taken:
        name = f"{base}_{n}"
        n += 1
    return name


# ---- OBJ, glTF and PNG models (a model file a person already has) -----------------------------------------------

MODEL_PREFIX = "shipswap_model/"
MODEL_UNITS = 100.0  # longest side of an OBJ or glTF model in game units before --scale/--offset/--auto-fit


def png_rgba(data, name):
    """(width, height, RGBA bytes) of a PNG picture: 8 or 16 bit, colour types 0, 2, 3, 4 and 6, not interlaced."""
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise SwapError(f"{name} is not a PNG picture")
    pos, ihdr, palette, trns, idat = 8, None, None, b"", bytearray()
    while pos + 8 <= len(data):
        length, kind = struct.unpack_from(">I4s", data, pos)
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if kind == b"IHDR":
            ihdr = struct.unpack(">IIBBBBB", body[:13])
        elif kind == b"PLTE":
            palette = body
        elif kind == b"tRNS":
            trns = body
        elif kind == b"IDAT":
            idat += body
        elif kind == b"IEND":
            break
    if ihdr is None:
        raise SwapError(f"{name} has no PNG header")
    width, height, depth, color, compression, filtering, interlace = ihdr
    if compression != 0 or filtering != 0 or interlace != 0:
        raise SwapError(f"{name}: only non-interlaced PNG pictures are read")
    if depth not in (8, 16) or color not in (0, 2, 3, 4, 6):
        raise SwapError(f"{name}: PNG depth {depth} colour type {color} is not read (use 8-bit RGB or RGBA)")
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[color]
    if color == 3 and palette is None:
        raise SwapError(f"{name}: PNG palette picture has no PLTE chunk")
    bpp = max(1, channels * depth // 8)
    stride = (width * channels * depth + 7) // 8
    try:
        raw = zlib.decompress(bytes(idat))
    except zlib.error as error:
        raise SwapError(f"{name}: PNG picture data is damaged ({error})")
    if len(raw) < height * (stride + 1):
        raise SwapError(f"{name}: PNG picture data is shorter than its size")
    rows, prev, p = [], bytearray(stride), 0
    for _ in range(height):
        kind = raw[p]
        line = bytearray(raw[p + 1:p + 1 + stride])
        p += 1 + stride
        if kind == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 0xFF
        elif kind == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 0xFF
        elif kind == 3:
            for i in range(stride):
                left = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 0xFF
        elif kind == 4:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pred = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[i] = (line[i] + pred) & 0xFF
        elif kind != 0:
            raise SwapError(f"{name}: PNG filter {kind} is not known")
        rows.append(bytes(line))
        prev = line
    out = bytearray()
    for row in rows:
        line = row[0::2] if depth == 16 else row
        if color == 6:
            out += line[:width * 4]
        elif color == 2:
            for i in range(0, width * 3, 3):
                out += line[i:i + 3] + b"\xff"
        elif color == 0:
            for value in line[:width]:
                out += bytes((value, value, value, 255))
        elif color == 4:
            for i in range(0, width * 2, 2):
                out += bytes((line[i], line[i], line[i], line[i + 1]))
        else:
            for index in line[:width]:
                base = index * 3
                if base + 3 > len(palette):
                    raise SwapError(f"{name}: a palette index is past the PNG palette")
                alpha = trns[index] if index < len(trns) else 255
                out += palette[base:base + 3] + bytes((alpha,))
    return width, height, bytes(out)


def texture_resource(width, height, rgba):
    """A binary texture the game uploads as RGBA32 pixels (OTEX version 1, TEX_FLAG_LOAD_AS_IMG, TextureFactory.cpp)."""
    body = struct.pack("<IIIIffI", 1, width, height, TEX_FLAG_LOAD_AS_IMG, 1.0, 1.0, len(rgba)) + rgba
    return resource_header(OTEX_TYPE, 1) + body


def png_texture(data, display_name):
    """(width, height, OTEX bytes) of a PNG texture; sides must be powers of two, from 1 to 1024."""
    width, height, rgba = png_rgba(data, display_name)
    if not (1 <= width <= 1024 and 1 <= height <= 1024) or width & (width - 1) or height & (height - 1):
        raise SwapError(f"texture {display_name} is {width}x{height}; the game needs power-of-two sides (e.g. 256x256, "
                        "at most 1024)")
    return width, height, texture_resource(width, height, rgba)


def mesh_vtx_command(name, count):
    return hash_command_words(0x32, name, (count << 12) | (count << 1))


def hash_command_words(opcode, ref_name, w0=0):
    ref = crc64(ref_name)
    return struct.pack("<IIII", (opcode << 24) | w0, 0, ref >> 32, ref & 0xFFFFFFFF)


def rdp_word(opcode, w1=0):
    return struct.pack("<II", opcode << 24, w1)


def texture_setup(name, width, height):
    """F3DEX commands that bind a texture resource the game uploads as RGBA32 pixels (as gsDPLoadTextureBlock)."""
    bits_s, bits_t = width.bit_length() - 1, height.bit_length() - 1
    out = hash_command_words(0x20, name, (3 << 19) | (width - 1))

    def set_tile(fmt, siz, line, tile, mask_t, mask_s):
        w0 = (0xF5 << 24) | (fmt << 21) | (siz << 19) | (line << 9)
        w1 = (tile << 24) | (mask_t << 14) | (mask_s << 4)
        return struct.pack("<II", w0, w1)

    out += set_tile(0, 3, 0, 7, bits_t, bits_s)  # load tile G_TX_LOADTILE
    out += rdp_word(0xE6)  # load sync
    lrs = min(width * height - 1, 4095)
    words = max(1, width * 4 // 8)
    dxt = (2048 + words - 1) // words
    out += struct.pack("<II", 0xF3 << 24, (7 << 24) | (lrs << 12) | dxt)  # load block
    out += rdp_word(0xE7)  # pipe sync
    out += set_tile(0, 3, (width * 2 + 7) >> 3, 0, bits_t, bits_s)  # render tile
    out += struct.pack("<II", 0xF2 << 24, (((width - 1) << 2) << 12) | ((height - 1) << 2))  # set tile size
    return out


def mesh_model(stem, groups):
    """Model entries of a mesh: one binary display list, binary vertex lists and OTEX textures.

    groups: {verts: [(x, y, z, u, v, r, g, b, a)], tris: [(i, j, k)], texture: None or (key, name, png bytes)}.
    The longest side of the whole mesh is MODEL_UNITS game units; u, v run 0..1 and are turned into the 5-bit
    fixed texture coordinates of a vertex (s = u * width * 32, t = v * height * 32).
    """
    groups = [group for group in groups if group["tris"]]
    if not groups:
        raise SwapError(f"{stem}: the model has no triangles; a ship model needs triangles")
    base = MODEL_PREFIX + "".join(ch if ch.isalnum() or ch in "-_." else "_" for ch in stem)
    entries = {}
    textures = {}
    for group in groups:
        texture = group.get("texture")
        if texture is None:
            white = base + "_white"
            if white not in entries:
                entries[white] = texture_resource(4, 4, b"\xff" * 64)
            group["_tex"] = (white, 4, 4)
        else:
            key, display, png = texture
            if key not in textures:
                width, height, payload = png_texture(png, display)
                name = f"{base}_tex_{len(textures)}"
                entries[name] = payload
                textures[key] = (name, width, height)
            group["_tex"] = textures[key]
    points = [(v[0], v[1], v[2]) for group in groups for v in group["verts"]]
    lo = [min(p[k] for p in points) for k in range(3)]
    hi = [max(p[k] for p in points) for k in range(3)]
    extent = max(hi[k] - lo[k] for k in range(3))
    factor = MODEL_UNITS / extent if extent > 1e-9 else 1.0

    def vertex_records(group):
        tex_name, width, height = group["_tex"]
        rows = []
        for x, y, z, u, v, r, g, b, a in group["verts"]:
            X, Y, Z = round(x * factor), round(y * factor), round(z * factor)
            if max(abs(X), abs(Y), abs(Z)) > 32767:
                raise SwapError(f"{stem}: a vertex coordinate is too far from the model origin for a game vertex "
                                "(16-bit); move the model near its origin")
            s = ((round(u * width * 32) + 32768) % 65536) - 32768
            t = ((round(v * height * 32) + 32768) % 65536) - 32768
            rgb = tuple(min(255, max(0, round(c))) for c in (r, g, b, a))
            rows.append((X, Y, Z, 0, s, t) + rgb)
        return rows

    def vertex_entry(name, rows):
        out = bytearray(resource_header(VTX_TYPE)) + struct.pack("<I", len(rows))
        for row in rows:
            out += struct.pack("<hhhHhhBBBB", *row)
        entries[name] = bytes(out)

    def tri_command(a, b, c):
        return struct.pack("<II", 0xBF << 24, (a << 17) | (b << 9) | (c << 1))

    body = bytearray(bytes([0x02]) + b"\xff" * 7)
    dl_name = base + "_dl"
    own = crc64(dl_name)
    body += struct.pack("<IIII", 0x33 << 24, 0xBEEFBEEF, own >> 32, own & 0xFFFFFFFF)
    for index, group in enumerate(groups):
        rows = vertex_records(group)
        body += texture_setup(*group["_tex"])
        base_v = f"{base}_v{index}"
        inside, across = {}, []
        for i, j, k in group["tris"]:
            if i == j or j == k or i == k:
                continue
            ci, cj, ck = i // 32, j // 32, k // 32
            if ci == cj == ck:
                inside.setdefault(ci, []).append((i % 32, j % 32, k % 32))
            else:
                across.append((i, j, k))
        for chunk in sorted(inside):
            part = rows[chunk * 32:(chunk + 1) * 32]
            name = f"{base_v}_c{chunk}"
            vertex_entry(name, part)
            body += mesh_vtx_command(name, len(part))
            for a, b, c in inside[chunk]:
                body += tri_command(a, b, c)
        for batch in range(0, len(across), 10):
            tris = across[batch:batch + 10]
            part = [rows[v] for tri in tris for v in tri]
            name = f"{base_v}_x{batch // 10}"
            vertex_entry(name, part)
            body += mesh_vtx_command(name, len(part))
            for t in range(len(tris)):
                body += tri_command(t * 3, t * 3 + 1, t * 3 + 2)
    body += struct.pack("<II", 0xB8 << 24, 0)
    entries[dl_name] = resource_header(DL_TYPE) + bytes(body)
    return entries, dl_name


def parse_mtl(path):
    """{material name: {"kd": (r, g, b) or None, "map_kd": file name or None}} of an MTL file."""
    materials, current = {}, None
    try:
        text = path.read_text(encoding="utf-8", errors="replace")
    except OSError as error:
        raise SwapError(f"cannot read the material file {path} ({error})")
    for raw in text.splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split()
        key = parts[0].lower()
        if key == "newmtl":
            current = line[len(parts[0]):].strip()
            materials[current] = {"kd": (1.0, 1.0, 1.0), "map_kd": None}
        elif current is None:
            continue
        elif key == "kd" and len(parts) >= 4:
            try:
                materials[current]["kd"] = tuple(float(v) for v in parts[1:4])
            except ValueError:
                raise SwapError(f"material {current} in {path} has a Kd line that is not three numbers")
        elif key == "map_kd" and len(parts) >= 2:
            name = line[len(parts[0]):].strip()
            materials[current]["map_kd"] = name.split("\"")[1] if '\"' in name else name.split()[-1]
    return materials


def read_obj_model(path):
    """Model entries of a Wavefront OBJ file: v (with optional r g b), vt, f, usemtl and mtllib (Kd, map_Kd PNG)."""
    try:
        text = path.read_text(encoding="utf-8", errors="replace")
    except OSError as error:
        raise SwapError(f"cannot read {path} ({error})")
    positions, colours, uvs, materials = [], [], [], {}
    faces = {}
    order, current = [], ""
    for raw in text.splitlines():
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        parts = line.split()
        key = parts[0].lower()
        if key == "v" and len(parts) >= 4:
            try:
                values = [float(v) for v in parts[1:7]]
            except ValueError:
                raise SwapError(f"{path}: a vertex line is not numbers")
            positions.append(tuple(values[:3]))
            if len(values) >= 6:
                colours.append(tuple(min(255, max(0, round(c * 255 if max(values[3:6]) <= 1.0 else c)))
                                     for c in values[3:6]))
            else:
                colours.append(None)
        elif key == "vt" and len(parts) >= 3:
            try:
                uvs.append((float(parts[1]), float(parts[2])))
            except ValueError:
                raise SwapError(f"{path}: a texture coordinate line is not numbers")
        elif key == "f" and len(parts) >= 4:
            corners = []
            for token in parts[1:]:
                bits = token.split("/")
                try:
                    vi = int(bits[0])
                    ti = int(bits[1]) if len(bits) > 1 and bits[1] else None
                except ValueError:
                    raise SwapError(f"{path}: a face line is not numbers")
                vi = vi - 1 if vi > 0 else len(positions) + vi
                if not 0 <= vi < len(positions):
                    raise SwapError(f"{path}: a face names vertex {bits[0]}, which is not in the file")
                if ti is not None:
                    ti = ti - 1 if ti > 0 else len(uvs) + ti
                    if not 0 <= ti < len(uvs):
                        raise SwapError(f"{path}: a face names texture coordinate {bits[1]}, which is not in the file")
                corners.append((vi, ti))
            if current not in faces:
                faces[current] = []
                order.append(current)
            for i in range(1, len(corners) - 1):
                faces[current].append((corners[0], corners[i], corners[i + 1]))
        elif key == "mtllib" and len(parts) >= 2:
            name = line[len(parts[0]):].strip()
            mm = path.parent / (name.split("\"")[1] if '\"' in name else name)
            materials.update(parse_mtl(mm))
        elif key == "usemtl":
            current = line[len(parts[0]):].strip()
    if not faces:
        raise SwapError(f"{path}: the OBJ file has no faces")
    groups, png_cache = [], {}
    for name in order:
        material = materials.get(name, {"kd": (1.0, 1.0, 1.0), "map_kd": None})
        kd = material["kd"] or (1.0, 1.0, 1.0)
        colour = tuple(min(255, max(0, round(c * 255))) for c in kd)
        texture = None
        if material["map_kd"]:
            image = (path.parent / material["map_kd"])
            if not image.is_file():
                raise SwapError(f"material {name or '(default)'}: texture {material['map_kd']} is not next to the OBJ")
            if image.suffix.lower() != ".png":
                raise SwapError(f"material {name or '(default)'}: texture {image.name} is not a PNG; export it as PNG")
            key = str(image.resolve())
            if key not in png_cache:
                png_cache[key] = image.read_bytes()
            texture = (key, image.name, png_cache[key])
        group = {"verts": [], "tris": [], "texture": texture}
        lookup = {}
        for face in faces[name]:
            tri = []
            for vi, ti in face:
                if (vi, ti) not in lookup:
                    x, y, z = positions[vi]
                    u, v = uvs[ti] if ti is not None else (0.0, 0.0)
                    r, g, b = colours[vi] if colours[vi] is not None else colour
                    lookup[(vi, ti)] = len(group["verts"])
                    group["verts"].append((x, y, z, u, 1.0 - v, r, g, b, 255))
                tri.append(lookup[(vi, ti)])
            group["tris"].append(tuple(tri))
        groups.append(group)
    entries, _dl = mesh_model(path.stem, groups)
    return entries


def read_glb(path):
    """(JSON document, BIN chunk or None) of a .glb file."""
    data = path.read_bytes()
    if data[:4] != b"glTF":
        raise SwapError(f"{path} is not a glTF binary file (.glb)")
    pos, doc, binary = 12, None, None
    while pos + 8 <= len(data):
        length, kind = struct.unpack_from("<II", data, pos)
        pos += 8
        chunk = data[pos:pos + length]
        pos += length
        if kind == 0x4E4F534A:
            try:
                doc = json.loads(chunk.decode("utf-8"))
            except (UnicodeDecodeError, ValueError) as error:
                raise SwapError(f"{path}: the glTF JSON is not well formed ({error})")
        elif kind == 0x004E4942:
            binary = chunk
    if doc is None:
        raise SwapError(f"{path}: the .glb file has no JSON chunk")
    return doc, binary


def read_gltf_model(path):
    """Model entries of a glTF (.gltf with .bin or data URIs, or .glb) file: triangles, UVs, colours and PNG pictures."""
    if path.suffix.lower() == ".glb":
        doc, glb = read_glb(path)
    else:
        try:
            doc = json.loads(path.read_text(encoding="utf-8"))
        except (OSError, ValueError) as error:
            raise SwapError(f"cannot read {path} as glTF JSON ({error})")
        glb = None
    folder = path.parent
    buffers = []
    for index, buf in enumerate(doc.get("buffers", [])):
        uri = buf.get("uri")
        if uri is None:
            if glb is None:
                raise SwapError(f"{path}: buffer {index} has no uri and there is no .glb BIN chunk")
            data = glb
        elif uri.startswith("data:"):
            header, _, payload = uri.partition(",")
            try:
                data = base64.b64decode(payload) if ";base64" in header else urllib.parse.unquote_to_bytes(payload)
            except ValueError as error:
                raise SwapError(f"{path}: a data URI is damaged ({error})")
        else:
            file = folder / urllib.parse.unquote(uri)
            if not file.is_file():
                raise SwapError(f"{path}: glTF buffer {uri} is not next to the model")
            data = file.read_bytes()
        if len(data) < buf.get("byteLength", 0):
            raise SwapError(f"{path}: glTF buffer {index} is shorter than its byteLength")
        buffers.append(data)

    component = {5120: ("b", 1, 127.0), 5121: ("B", 1, 255.0), 5122: ("h", 2, 32767.0), 5123: ("H", 2, 65535.0),
                 5125: ("I", 4, 4294967295.0), 5126: ("f", 4, 1.0)}
    counts = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}

    def read_accessor(index):
        acc = doc["accessors"][index]
        if "bufferView" not in acc:
            raise SwapError(f"{path}: an accessor has no bufferView")
        view = doc["bufferViews"][acc["bufferView"]]
        kind, size, scale = component[acc["componentType"]]
        ncomp = counts[acc["type"]]
        stride = view.get("byteStride") or ncomp * size
        at = view.get("byteOffset", 0) + acc.get("byteOffset", 0)
        data = buffers[view["buffer"]]
        fmt = "<" + kind * ncomp
        out = []
        for k in range(acc["count"]):
            off = at + k * stride
            if off + ncomp * size > len(data):
                raise SwapError(f"{path}: glTF accessor {index} reads past its buffer")
            values = struct.unpack_from(fmt, data, off)
            if acc.get("normalized") and kind != "f":
                values = tuple(v / scale for v in values)
            out.append(values if ncomp > 1 else values[0])
        return out

    def trs(node):
        t = node.get("translation", (0.0, 0.0, 0.0))
        q = node.get("rotation", (0.0, 0.0, 0.0, 1.0))
        s = node.get("scale", (1.0, 1.0, 1.0))
        x, y, z, w = q
        rot = ((1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)),
               (2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)),
               (2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)))
        return tuple(rot[r][c] * s[c] if r < 3 else 0.0 for c in range(3) for r in range(4)) + tuple(t) + (1.0,)

    def cmul(a, b):
        return tuple(sum(a[k * 4 + r] * b[c * 4 + k] for k in range(4)) for c in range(4) for r in range(4))

    def xform(m, p):
        x, y, z = p
        return (m[0] * x + m[4] * y + m[8] * z + m[12], m[1] * x + m[5] * y + m[9] * z + m[13],
                m[2] * x + m[6] * y + m[10] * z + m[14])

    identity = (1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0)
    instances, nodes = [], doc.get("nodes", [])

    def walk(index, parent):
        if not 0 <= index < len(nodes):
            raise SwapError(f"{path}: a glTF node number is past the node list")
        node = nodes[index]
        local = tuple(node["matrix"]) if "matrix" in node else trs(node)
        world = cmul(parent, local)
        if "mesh" in node:
            instances.append((node["mesh"], world))
        for child in node.get("children", []):
            walk(child, world)

    scenes = doc.get("scenes", [])
    roots = scenes[doc.get("scene", 0)].get("nodes", []) if scenes else list(range(len(nodes)))
    for root_node in roots:
        walk(root_node, identity)
    if not instances:
        instances = [(index, identity) for index in range(len(doc.get("meshes", [])))]
    images_cache = {}

    def gltf_texture(material):
        pbr = material.get("pbrMetallicRoughness", {})
        factor = tuple(min(255, max(0, round(c * 255))) for c in pbr.get("baseColorFactor", (1, 1, 1, 1)))
        ref = pbr.get("baseColorTexture")
        if ref is None:
            return factor, None
        try:
            image_index = doc["textures"][ref["index"]]["source"]
            image = doc["images"][image_index]
        except (KeyError, IndexError, TypeError):
            raise SwapError(f"{path}: a baseColorTexture does not name an image")
        if "bufferView" in image:
            view = doc["bufferViews"][image["bufferView"]]
            at = view.get("byteOffset", 0)
            data = buffers[view["buffer"]][at:at + view["byteLength"]]
            key, display = f"{path}:image{image_index}", image.get("name", f"image {image_index}")
        else:
            uri = image.get("uri", "")
            if uri.startswith("data:"):
                header, _, payload = uri.partition(",")
                try:
                    data = base64.b64decode(payload)
                except ValueError as error:
                    raise SwapError(f"{path}: an image data URI is damaged ({error})")
                key, display = f"{path}:image{image_index}", image.get("name", f"image {image_index}")
            else:
                file = folder / urllib.parse.unquote(uri)
                if not file.is_file():
                    raise SwapError(f"{path}: glTF image {uri} is not next to the model")
                data, key, display = file.read_bytes(), str(file.resolve()), file.name
        if not data.startswith(b"\x89PNG"):
            raise SwapError(f"{path}: texture image {display} is not a PNG; export it as PNG")
        images_cache[key] = data
        return factor, (key, display, data)

    meshes = doc.get("meshes", [])
    materials = doc.get("materials", [])
    groups = []
    for mesh_index, world in instances:
        if not 0 <= mesh_index < len(meshes):
            raise SwapError(f"{path}: a glTF mesh number is past the mesh list")
        for primitive in meshes[mesh_index].get("primitives", []):
            mode = primitive.get("mode", 4)
            if mode not in (4, 5, 6):
                continue  # points and lines are not a ship
            attributes = primitive.get("attributes", {})
            if "POSITION" not in attributes:
                raise SwapError(f"{path}: a mesh has no POSITION")
            positions = read_accessor(attributes["POSITION"])
            uvs = read_accessor(attributes["TEXCOORD_0"]) if "TEXCOORD_0" in attributes else None
            vcols = read_accessor(attributes["COLOR_0"]) if "COLOR_0" in attributes else None
            for label, values in (("TEXCOORD_0", uvs), ("COLOR_0", vcols)):
                if values is not None and len(values) != len(positions):
                    raise SwapError(f"{path}: a mesh has {len(positions)} vertices but {len(values)} {label} values")
            if primitive.get("indices") is not None:
                order = read_accessor(primitive["indices"])
            else:
                order = list(range(len(positions)))
            if mode == 4:
                tris = [tuple(order[i:i + 3]) for i in range(0, len(order) - 2, 3)]
            elif mode == 5:
                tris = []
                for i in range(len(order) - 2):
                    a, b, c = order[i], order[i + 1], order[i + 2]
                    tris.append((a, b, c) if i % 2 == 0 else (b, a, c))
            else:
                tris = [(order[0], order[i], order[i + 1]) for i in range(1, len(order) - 1)]
            material = materials[primitive["material"]] if primitive.get("material") is not None else {}
            factor, texture = gltf_texture(material)
            group = {"verts": [], "tris": [], "texture": texture}
            for index, raw in enumerate(positions):
                x, y, z = xform(world, raw)
                u, v = uvs[index] if uvs is not None else (0.0, 0.0)
                if vcols is not None:
                    col = vcols[index]
                    scale = 255.0 if max(col[:3]) <= 1.0 else 1.0
                    col = tuple(c * scale for c in col[:3]) + ((col[3] * 255.0 if len(col) > 3 and col[3] <= 1.0 else
                                                               (col[3] if len(col) > 3 else 255.0)),)
                else:
                    col = (255, 255, 255, 255)
                rgba = (col[0] * factor[0] / 255.0, col[1] * factor[1] / 255.0, col[2] * factor[2] / 255.0,
                        col[3] * factor[3] / 255.0)
                group["verts"].append((x, y, z, u, v) + tuple(min(255, max(0, round(c))) for c in rgba))
            for a, b, c in tris:
                if not (0 <= a < len(positions) and 0 <= b < len(positions) and 0 <= c < len(positions)):
                    raise SwapError(f"{path}: a triangle names a vertex that is not in its mesh")
                group["tris"].append((a, b, c))
            if group["tris"]:
                groups.append(group)
    if not groups:
        raise SwapError(f"{path}: the glTF file has no triangles")
    entries, _dl = mesh_model(path.stem, groups)
    return entries


def compile_swap(archive, model, dl_name, scale, offset, auto_fit=False, report_only=False, slot="arwing"):
    """Builds the mod's resources for a ship of sf64.o2r (model None) or a model in the mod format (model entries).

    Walks the main display list in draw order: vertex loads get the matrix in effect at that point, called display
    lists of the model are copied under new names, matrices and pops are applied to the walk and replaced by no-ops.
    slot picks the body the model takes the place of (SLOTS: see --list).
    Returns a report dict: resources, hidden limbs, moved vertex names, copied textures/lights, placement, box,
    display list names, referenced resources, counts, notes and unused model entries. With report_only a missing
    texture or light set is reported instead of raising.
    """
    spec = SLOTS[slot]
    body_dl = spec["bodies"][0]
    pose = spec["pose"]
    prefix = spec["prefix"]
    names = set(archive.namelist())
    base_by_hash = {crc64(n): n for n in names}
    by_hash = dict(base_by_hash)
    if model is not None:
        by_hash.update({crc64(n): n for n in model})

    def read(name):
        if model is not None and name in model:
            return model[name]
        return archive.read(name)

    def path_entry(source_name, path, what):
        """(entry name, where) a file path of an XML display list names: where is "model", "sf64.o2r" or "missing"."""
        if path.startswith(">"):
            raise SwapError(f"{source_name} names {what} by a segmented address ({path}); give a path to a resource "
                            "in the model or sf64.o2r")
        entry = path[7:] if path.startswith("__OTR__") else path
        if not entry:
            raise SwapError(f"{source_name} names {what} with an empty Path")
        if model is not None and entry in model:
            return entry, "model"
        if entry in names:
            return entry, "sf64.o2r"
        return entry, "missing"

    state = {"matrix": [IDENTITY], "usages": [], "usage_ids": {}, "dls": [], "refs": [], "active": [], "slots": {},
             "triangles": [], "notes": [], "used": set()}
    taken = set(names) | {body_dl}

    def note(text):
        if text not in state["notes"]:
            state["notes"].append(text)

    def walk_dl(source_name, data, out_name):
        if model is not None and source_name in model:
            state["used"].add(source_name)
        root = xml_root(data, source_name)
        dl_id = len(state["dls"])
        ops = []
        if root is not None:
            parsed = parse_xml_display_list(data, source_name)
            for tag in parsed["unknown"]:
                note(f"{source_name}: element <{tag}> is not one the game's XML reader knows (the game turns it "
                     "into a pipe sync)")
            root = parsed["root"]
            commands = []
            for kind, arg, element in parsed["commands"]:
                if kind == "vtx":
                    commands.append((element, "vtx", ("path", arg[0], arg[1], arg[2], arg[3])))
                elif kind == "ref":
                    commands.append((element, "ref", ("path", arg[0], arg[1])))
                elif kind == "call":
                    commands.append((element, "call", ("path", arg[0], arg[1])))
                elif kind == "mtx":
                    commands.append((element, "mtx", ("path", arg[0], arg[1])))
                else:
                    commands.append((element, "tri", arg))
            state["dls"].append({"source": source_name, "out": out_name, "data": None, "root": root,
                                 "has_end": parsed["has_end"], "ops": ops})
        else:
            parsed = parse_display_list(data, source_name)
            commands = []
            for off, ref, w0 in parsed["vertices"]:
                count = (w0 >> 12) & 0xFF
                first = max((w0 >> 1) & 0x7F, count) - count
                commands.append((off, "vtx", ("hash", ref, count, first, 0)))
            commands += [(off, "ref", ("hash", ref, opcode)) for off, ref, opcode in parsed["refs"]]
            commands += [(off, "call", ("hash", ref, flags)) for off, ref, flags in parsed["calls"]]
            commands += [(off - 8, "mtx", ("hash", ref, flags)) for off, ref, flags in parsed["matrices"]]
            commands += [(off, "pop", None) for off in parsed["pops"]]
            commands += [(off, "tri", (v0, v1, v2)) for off, v0, v1, v2 in parsed["triangles"]]
            commands.sort(key=lambda item: item[0])
            ops.append((parsed["marker"], "marker", out_name))
            state["dls"].append({"source": source_name, "out": out_name, "data": data, "root": None,
                                 "has_end": True, "ops": ops, "marker": parsed["marker"]})
        state["active"].append(source_name)
        for target, kind, arg in commands:
            if kind == "vtx":
                if arg[0] == "hash":
                    vname = by_hash.get(arg[1])
                    if vname is None:
                        raise SwapError(f"{source_name} names a vertex list that is in neither the model nor "
                                        f"sf64.o2r (hash {arg[1]:016x})")
                else:
                    vname, where = path_entry(source_name, arg[1], "a vertex list")
                    if where == "missing":
                        raise SwapError(f"{source_name} names a vertex list that is in neither the model nor "
                                        f"sf64.o2r ({arg[1]})")
                if model is not None and vname in model:
                    state["used"].add(vname)
                count, first, voff = arg[2], arg[3], arg[4]
                if count < 0 or first < 0 or voff < 0:
                    raise SwapError(f"{source_name} loads a vertex list with a negative count, slot or offset")
                key = (vname, mat_key(state["matrix"][-1]))
                uid = state["usage_ids"].get(key)
                if uid is None:
                    uid = len(state["usages"])
                    state["usage_ids"][key] = uid
                    state["usages"].append((vname, state["matrix"][-1]))
                ops.append((target, "vtx", uid))
                for i in range(count):
                    state["slots"][first + i] = (uid, voff + i)
            elif kind == "tri":
                try:
                    slots = [state["slots"][v] for v in arg]
                except KeyError:
                    continue  # a slot this list never loaded: nothing to draw
                state["triangles"].append(slots)
            elif kind == "ref":
                state["refs"].append(arg)
            elif kind == "call":
                if arg[2] & DL_NOPUSH:
                    raise SwapError(f"{source_name} uses a branch display list call; the game's renderer does not "
                                    "accept one")
                if arg[0] == "hash":
                    sub_name = by_hash.get(arg[1])
                    if sub_name is None:
                        raise SwapError(f"{source_name} calls a display list that is in neither the model nor "
                                        f"sf64.o2r (hash {arg[1]:016x})")
                    where = "model" if model is not None and sub_name in model else "elsewhere"
                else:
                    sub_name, where = path_entry(source_name, arg[1], "a display list")
                    if where == "missing":
                        raise SwapError(f"{source_name} calls a display list that is in neither the model nor "
                                        f"sf64.o2r ({arg[1]})")
                if where == "model":
                    if sub_name in state["active"]:
                        raise SwapError(f"{source_name} calls {sub_name} again while it is drawn (a loop)")
                    sub_out = swap_name(sub_name, names, taken)
                    taken.add(sub_out)
                    sub_id = walk_dl(sub_name, model[sub_name], sub_out)
                    ops.append((target, "call", sub_id))
                elif not is_identity(state["matrix"][-1]):
                    raise SwapError(f"{source_name} calls {sub_name} from sf64.o2r under a matrix; this tool cannot "
                                    "move its vertices")
                # else: the called list is in sf64.o2r and draws as it is, with no matrix on top
            elif kind == "mtx":
                if arg[2] & MTX_PROJECTION:
                    raise SwapError(f"{source_name} sets a projection matrix; only modelview matrices are copied")
                if arg[0] == "hash":
                    mname = by_hash.get(arg[1])
                    if mname is None:
                        raise SwapError(f"{source_name} sets a matrix that is in neither the model nor sf64.o2r "
                                        f"(hash {arg[1]:016x})")
                else:
                    mname, where = path_entry(source_name, arg[1], "a matrix")
                    if where == "missing":
                        raise SwapError(f"{source_name} sets a matrix that is in neither the model nor sf64.o2r "
                                        f"({arg[1]})")
                if model is not None and mname in model:
                    state["used"].add(mname)
                matrix = read_matrix(read(mname), mname)
                stack = state["matrix"]
                if arg[2] & MTX_PUSH:
                    if len(stack) >= MAX_MATRIX_STACK:
                        raise SwapError(f"{source_name} pushes more than {MAX_MATRIX_STACK - 1} matrices")
                    stack.append(stack[-1])
                if arg[2] & MTX_LOAD:
                    stack[-1] = matrix
                else:  # G_MTX_MUL: top = matrix * top (row vectors: the new matrix acts first)
                    stack[-1] = mat_mul(matrix, stack[-1])
                ops.append((target, "remove" if root is not None else "nop16", None))
            elif kind == "pop":
                if len(state["matrix"]) <= 1:
                    raise SwapError(f"{source_name} pops a matrix it did not push")
                state["matrix"].pop()
                ops.append((target, "nop8", None))
        state["active"].pop()
        return dl_id

    walk_dl(dl_name, read(dl_name), body_dl)

    # The box of the model in ship space after its own matrices (before scale and offset), and its vertex count.
    lo, hi, vertex_count = [None, None, None], [None, None, None], 0
    transformed = []
    for vname, m in state["usages"]:
        points = vertex_points(read(vname), vname)
        vertex_count += len(points)
        moved = []
        for x, y, z in points:
            p = (x * m[0][0] + y * m[1][0] + z * m[2][0] + m[3][0],
                 x * m[0][1] + y * m[1][1] + z * m[2][1] + m[3][1],
                 x * m[0][2] + y * m[1][2] + z * m[2][2] + m[3][2])
            moved.append(p)
            for k in range(3):
                lo[k] = p[k] if lo[k] is None else min(lo[k], p[k])
                hi[k] = p[k] if hi[k] is None else max(hi[k], p[k])
        transformed.append(moved)
    if not state["usages"]:
        raise SwapError(f"{dl_name} draws no vertices; a ship model needs at least one vertex command")
    box = (tuple(lo), tuple(hi))
    if auto_fit:
        scale, offset = auto_fit_placement(box, spec["box"], spec["center"])

    # The placed model in ship space (after the matrices, scale and offset): all its points and its triangles, for
    # the preview picture.
    ox, oy, oz = offset
    placed = [[(px * scale + ox, py * scale + oy, pz * scale + oz) for px, py, pz in moved] for moved in transformed]
    model_points = [p for moved in placed for p in moved]
    model_triangles = []
    for slots in state["triangles"]:
        corners = [placed[uid][index] for uid, index in slots if index < len(placed[uid])]
        if len(corners) == 3:
            model_triangles.append(tuple(corners))

    resources = {}
    usage_names = []
    for vname, m in state["usages"]:
        new_name = swap_name(vname, names, taken, prefix)
        taken.add(new_name)
        usage_names.append(new_name)
        resources[new_name] = moved_vertices(read(vname), scale, offset, vname, matrix=m, pose=pose)

    for dl in state["dls"]:
        if dl["root"] is not None:
            root = dl["root"]
            for target, kind, arg in dl["ops"]:
                if kind == "vtx":
                    target.set("Path", usage_names[arg])
                elif kind == "call":
                    target.set("Path", state["dls"][arg]["out"])
                elif kind == "remove":
                    root.remove(target)
            if not dl["has_end"]:
                ET.SubElement(root, "EndDisplayList")
            resources[dl["out"]] = ET.tostring(root, encoding="unicode").encode("utf-8")
            continue
        out = bytearray(dl["data"])
        for off, kind, arg in dl["ops"]:
            if kind == "marker":
                h = crc64(dl["out"])
                struct.pack_into("<II", out, off, h >> 32, h & 0xFFFFFFFF)
            elif kind == "vtx":
                h = crc64(usage_names[arg])
                struct.pack_into("<II", out, off, h >> 32, h & 0xFFFFFFFF)
            elif kind == "call":
                h = crc64(state["dls"][arg]["out"])
                struct.pack_into("<II", out, off, h >> 32, h & 0xFFFFFFFF)
            elif kind == "nop16":
                struct.pack_into("<IIII", out, off, OP_NOOP << 24, 0, OP_NOOP << 24, 0)
            elif kind == "nop8":
                struct.pack_into("<II", out, off, OP_NOOP << 24, 0)
        resources[dl["out"]] = bytes(out)

    # More entries that draw the same ship get a copy of the main display list, its marker named for that entry.
    for extra in spec["bodies"][1:]:
        extra_data = bytearray(resources[body_dl])
        if state["dls"][0]["root"] is None:
            h = crc64(extra)
            struct.pack_into("<II", extra_data, state["dls"][0]["marker"], h >> 32, h & 0xFFFFFFFF)
        resources[extra] = bytes(extra_data)

    refs_report, copied, seen_refs = [], 0, set()
    for ref_kind, value, opcode in state["refs"]:
        if ref_kind == "hash":
            what = "texture" if opcode == OP_TEX else "light set"
            rname = by_hash.get(value)
            if rname is not None and model is not None and rname in model:
                source = "model"
                state["used"].add(rname)
                if rname not in resources:
                    resources[rname] = model[rname]
                    copied += 1
            elif rname is not None:
                source = "sf64.o2r"
            else:
                source = "missing"
                if model is not None and not report_only:
                    raise SwapError(f"{dl_name} names a {what} (hash {value:016x}) that is in neither the model nor "
                                    "sf64.o2r")
            shown, key, shown_hash = rname, ("hash", value, opcode), value
        else:
            what = "texture"
            shown, source = path_entry(dl_name, value, "a texture")
            if source == "model":
                state["used"].add(shown)
                if shown not in resources:
                    resources[shown] = model[shown]
                    copied += 1
            elif source == "missing" and not report_only:
                raise SwapError(f"{dl_name} names a texture that is in neither the model nor sf64.o2r ({value})")
            key, shown_hash = ("path", value), crc64(value)
        if key not in seen_refs:
            seen_refs.add(key)
            refs_report.append((what, shown, shown_hash, source))

    hidden = slot_resources(archive, base_by_hash, resources, spec)
    unused = sorted(set(model) - state["used"]) if model is not None else []
    return {"resources": resources, "hidden": hidden, "vertices": usage_names, "copied": copied, "scale": scale,
            "offset": offset, "auto_fit": auto_fit, "box": box, "display_lists": [dl["out"] for dl in state["dls"]],
            "refs": refs_report, "vertex_count": vertex_count, "points": model_points, "triangles": model_triangles,
            "slot": slot, "notes": state["notes"], "unused": unused, "bodies": list(spec["bodies"])}


def print_info(report, title, out):
    names = report["display_lists"]
    (x0, y0, z0), (x1, y1, z1) = report["box"]
    print(f"ship_swap: {title}")
    print(f"  would write {len(report['resources'])} entries to {out} (nothing written now)")
    print(f"  display lists: {len(names)}: {', '.join(names).replace('ast_arwing/shipswap_', '...')}")
    print(f"  vertex lists copied and moved: {len(report['vertices'])} ({report['vertex_count']} vertices)")
    print(f"  model box (x right, y up, z forward): x {x0:.1f}..{x1:.1f}, y {y0:.1f}..{y1:.1f}, z {z0:.1f}..{z1:.1f}")
    print(f"  placement: scale {report['scale']:g}, offset {report['offset']}"
          f"{' (auto-fit)' if report['auto_fit'] else ''}")
    if report["refs"]:
        print("  textures and light sets:")
        for what, rname, ref, source in report["refs"]:
            state = {"model": "copied from the model", "sf64.o2r": "in sf64.o2r",
                     "missing": "MISSING (not in the model nor in sf64.o2r)"}[source]
            print(f"    {what} {rname or f'(hash {ref:016x})'}: {state}")
    print(f"  limbs hidden: {', '.join(report['hidden']) if report['hidden'] else 'none'}")
    print_notes(report)


def print_notes(report):
    """Lines for XML elements the game ignores and model entries the chosen list does not use."""
    for note in report.get("notes", []):
        print(f"  note: {note}")
    if report.get("unused"):
        print(f"  note: model entries not used: {', '.join(report['unused'])}")


# ---- preview picture ---------------------------------------------------------------------------------------------

PNG_BACKGROUND = (20, 22, 28)
PNG_PANEL = (32, 36, 46)
PNG_BOX = (110, 220, 130)  # the Arwing body box
PNG_MODEL = (90, 150, 230)  # the placed model
PNG_TEXT = (210, 214, 224)
PREVIEW_PANEL_W, PREVIEW_PANEL_H = 360, 300
PREVIEW_MARGIN, PREVIEW_GAP, PREVIEW_LABEL, PREVIEW_INNER = 16, 24, 22, 10
# A 5x7 font for the two labels only: the letters and signs they use.
PREVIEW_GLYPHS = {
    " ": ("00000",) * 7,
    ",": ("00000", "00000", "00000", "00000", "00100", "00100", "01000"),
    ":": ("00000", "00100", "00100", "00000", "00100", "00100", "00000"),
    "D": ("11110", "10001", "10001", "10001", "10001", "10001", "11110"),
    "E": ("11111", "10000", "10000", "11110", "10000", "10000", "11111"),
    "G": ("01111", "10000", "10000", "10111", "10001", "10001", "01110"),
    "H": ("10001", "10001", "10001", "11111", "10001", "10001", "10001"),
    "I": ("01110", "00100", "00100", "00100", "00100", "00100", "01110"),
    "N": ("10001", "11001", "10101", "10011", "10001", "10001", "10001"),
    "O": ("01110", "10001", "10001", "10001", "10001", "10001", "01110"),
    "P": ("11110", "10001", "10001", "11110", "10000", "10000", "10000"),
    "R": ("11110", "10001", "10001", "11110", "10100", "10010", "10001"),
    "S": ("01111", "10000", "10000", "01110", "00001", "00001", "11110"),
    "T": ("11111", "00100", "00100", "00100", "00100", "00100", "00100"),
    "U": ("10001", "10001", "10001", "10001", "10001", "10001", "01110"),
    "W": ("10001", "10001", "10001", "10101", "10101", "10101", "01010"),
    "X": ("10001", "10001", "01010", "00100", "01010", "10001", "10001"),
    "Y": ("10001", "10001", "01010", "00100", "00100", "00100", "00100"),
    "Z": ("11111", "00001", "00010", "00100", "01000", "10000", "11111"),
}


def write_png(path, width, height, image):
    """A PNG (8-bit RGB, no filter) of width x height pixels stored as a bytearray, 3 bytes a pixel."""
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    raw = bytearray()
    for y in range(height):
        raw.append(0)
        start = y * width * 3
        raw += image[start:start + width * 3]
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b"")
    path.parent.mkdir(parents=True, exist_ok=True)
    temp = path.with_name(path.name + ".tmp")
    temp.write_bytes(png)
    temp.replace(path)


def write_preview(path, report):
    """Draw the placed model (blue) and the Arwing body box (green) into a PNG: left the side view (z right, y up),
    right the top view (z right, x down), the same scale in both. Triangles are filled; a model without triangles
    shows its vertices as dots."""
    box = SLOTS[report["slot"]]["box"]
    pts = list(report["points"])
    for tri in report["triangles"]:
        pts.extend(tri)
    xs = [p[0] for p in pts] + [box[0][0], box[1][0]]
    ys = [p[1] for p in pts] + [box[0][1], box[1][1]]
    zs = [p[2] for p in pts] + [box[0][2], box[1][2]]
    zc, yc, xc = (min(zs) + max(zs)) / 2.0, (min(ys) + max(ys)) / 2.0, (min(xs) + max(xs)) / 2.0
    inner_w, inner_h = PREVIEW_PANEL_W - 2 * PREVIEW_INNER, PREVIEW_PANEL_H - 2 * PREVIEW_INNER
    scale = min(inner_w / max(max(zs) - min(zs), 1e-6), inner_h / max(max(ys) - min(ys), 1e-6),
                inner_h / max(max(xs) - min(xs), 1e-6))
    width = PREVIEW_MARGIN * 2 + PREVIEW_PANEL_W * 2 + PREVIEW_GAP
    height = PREVIEW_MARGIN * 2 + PREVIEW_LABEL + PREVIEW_PANEL_H
    image = bytearray(bytes(PNG_BACKGROUND) * (width * height))
    side_x0, top_x0 = PREVIEW_MARGIN, PREVIEW_MARGIN + PREVIEW_PANEL_W + PREVIEW_GAP
    panel_y0 = PREVIEW_MARGIN + PREVIEW_LABEL

    def put(x, y, color):
        if 0 <= x < width and 0 <= y < height:
            i = (y * width + x) * 3
            image[i:i + 3] = bytes(color)

    def rect(x0, y0, x1, y1, color):
        x0, x1 = max(0, x0), min(width, x1)
        if x0 >= x1:
            return
        line = bytes(color) * (x1 - x0)
        for y in range(max(0, y0), min(height, y1)):
            i = (y * width + x0) * 3
            image[i:i + len(line)] = line

    def outline(x0, y0, x1, y1, color):
        rect(x0, y0, x1, y0 + 1, color)
        rect(x0, y1 - 1, x1, y1, color)
        rect(x0, y0, x0 + 1, y1, color)
        rect(x1 - 1, y0, x1, y1, color)

    def fill_triangle(a, b, c, color):
        ax, ay = a
        bx, by = b
        cx, cy = c
        if (bx - ax) * (cy - ay) - (by - ay) * (cx - ax) == 0.0:
            return
        x0 = max(0, int(math.floor(min(ax, bx, cx))))
        x1 = min(width - 1, int(math.ceil(max(ax, bx, cx))))
        y0 = max(0, int(math.floor(min(ay, by, cy))))
        y1 = min(height - 1, int(math.ceil(max(ay, by, cy))))
        for y in range(y0, y1 + 1):
            py = y + 0.5
            for x in range(x0, x1 + 1):
                px = x + 0.5
                e0 = (bx - ax) * (py - ay) - (by - ay) * (px - ax)
                e1 = (cx - bx) * (py - by) - (cy - by) * (px - bx)
                e2 = (ax - cx) * (py - cy) - (ay - cy) * (px - cx)
                if (e0 >= 0 and e1 >= 0 and e2 >= 0) or (e0 <= 0 and e1 <= 0 and e2 <= 0):
                    put(x, y, color)

    def to_side(x, y, z):
        return (side_x0 + PREVIEW_PANEL_W / 2.0 + (z - zc) * scale,
                panel_y0 + PREVIEW_PANEL_H / 2.0 - (y - yc) * scale)

    def to_top(x, y, z):
        return (top_x0 + PREVIEW_PANEL_W / 2.0 + (z - zc) * scale,
                panel_y0 + PREVIEW_PANEL_H / 2.0 + (x - xc) * scale)

    rect(side_x0, panel_y0, side_x0 + PREVIEW_PANEL_W, panel_y0 + PREVIEW_PANEL_H, PNG_PANEL)
    rect(top_x0, panel_y0, top_x0 + PREVIEW_PANEL_W, panel_y0 + PREVIEW_PANEL_H, PNG_PANEL)
    if report["triangles"]:
        for tri in report["triangles"]:
            for project in (to_side, to_top):
                fill_triangle(project(*tri[0]), project(*tri[1]), project(*tri[2]), PNG_MODEL)
    else:
        for point in report["points"]:
            for project in (to_side, to_top):
                px, py = project(*point)
                rect(int(round(px)) - 1, int(round(py)) - 1, int(round(px)) + 1, int(round(py)) + 1, PNG_MODEL)
    (bx0, by0, bz0), (bx1, by1, bz1) = box
    sx0, sy0 = to_side(0.0, by0, bz0)
    sx1, sy1 = to_side(0.0, by1, bz1)
    outline(int(round(min(sx0, sx1))), int(round(min(sy0, sy1))),
            int(round(max(sx0, sx1))) + 1, int(round(max(sy0, sy1))) + 1, PNG_BOX)
    tx0, ty0 = to_top(bx0, 0.0, bz0)
    tx1, ty1 = to_top(bx1, 0.0, bz1)
    outline(int(round(min(tx0, tx1))), int(round(min(ty0, ty1))),
            int(round(max(tx0, tx1))) + 1, int(round(max(ty0, ty1))) + 1, PNG_BOX)
    for text, x, y in (("SIDE: Z RIGHT, Y UP", side_x0, PREVIEW_MARGIN),
                       ("TOP: Z RIGHT, X DOWN", top_x0, PREVIEW_MARGIN)):
        for i, ch in enumerate(text):
            for ry, row in enumerate(PREVIEW_GLYPHS.get(ch, PREVIEW_GLYPHS[" "])):
                for rx, bit in enumerate(row):
                    if bit == "1":
                        put(x + i * 6 + rx, y + ry, PNG_TEXT)
    write_png(path, width, height, image)


def emit_preview(preview, report):
    if preview is not None:
        write_preview(preview, report)
        print(f"  preview (side and top): {preview}")


def write_archive(path, resources):
    path.parent.mkdir(parents=True, exist_ok=True)
    temp = path.with_name(path.name + ".tmp")
    with zipfile.ZipFile(temp, "w", zipfile.ZIP_DEFLATED) as archive:
        for name in sorted(resources):
            info = zipfile.ZipInfo(name, date_time=(2020, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            info.create_system = 0
            archive.writestr(info, resources[name])
    temp.replace(path)


def find_archive(given, required=True):
    if given:
        path = Path(given)
        if not path.is_file():
            raise SwapError(f"no file at {path}")
        return path
    for folder in ARCHIVE_FOLDERS:
        path = ROOT / folder / ARCHIVE_NAME
        if path.is_file():
            return path
    if required:
        raise SwapError(f"no {ARCHIVE_NAME} in {', '.join(ARCHIVE_FOLDERS)}; name yours with --o2r <file>")
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--ship", choices=sorted(SHIPS), help="a ship already in sf64.o2r to draw in place of the Arwing")
    parser.add_argument("--model", type=Path, help="your own ship model in the mod format: an .o2r/.otr/.zip archive or "
                        "a folder of files named by game path (display lists, vertex lists, textures, light sets; "
                        "binary or XML text)")
    parser.add_argument("--model-dl", help="the display list to use when --model has more than one")
    parser.add_argument("--slot", choices=sorted(SLOTS), default="arwing", help="what the model takes the place of: "
                        "the Arwing (default; every Arwing on screen: players, wingmen, title), the wingmen's ships "
                        "(Bill and Katt), the Landmaster, the Blue Marine, an enemy ship (Venom fighters, Attackers, "
                        "Star Wolf's ships) or a boss drawn from one display list; --list names every slot")
    parser.add_argument("--scale", type=float, help="scale of your --model (default 1.0)")
    parser.add_argument("--offset", help="x,y,z offset of your --model in ship space, x right, y up, z forward "
                        "(default 0,0,0)")
    parser.add_argument("--auto-fit", action="store_true", help="with --model: choose --scale and --offset so the "
                        "model fills the slot's body box and is centred there (the Arwing body: 96 wide, 133 long)")
    parser.add_argument("--info", action="store_true", help="with --ship or --model: print the box, placement and "
                        "referenced resources, and write nothing")
    parser.add_argument("--preview", type=Path, help="with --ship or --model: also write a PNG picture of the placed "
                        "model and the Arwing body box: left the side view (z right, y up), right the top view "
                        "(z right, x down)")
    parser.add_argument("--list", action="store_true", help="list the ships and whether this sf64.o2r has them")
    parser.add_argument("--remove", action="store_true", help="delete the mod archive this tool writes")
    parser.add_argument("--o2r", type=Path, help=f"your {ARCHIVE_NAME}; default: the first in {', '.join(ARCHIVE_FOLDERS)}")
    parser.add_argument("--out", type=Path, help=f"the mod archive to write; default: mods/{MOD_FILE} next to the sf64.o2r")
    args = parser.parse_args()
    if sum(bool(x) for x in (args.ship, args.model, args.list, args.remove)) != 1:
        parser.error("give one of --ship NAME, --model FILE, --list or --remove")
    if args.info and not (args.ship or args.model):
        parser.error("--info goes with --ship NAME or --model FILE")
    if args.preview and not (args.ship or args.model):
        parser.error("--preview goes with --ship NAME or --model FILE")
    if args.model is None and (args.model_dl or args.scale is not None or args.offset is not None or args.auto_fit):
        parser.error("--model-dl, --scale, --offset and --auto-fit go with --model FILE")
    if args.ship and args.slot != "arwing":
        parser.error("--ship is for the Arwing slot; use --model with --slot")
    if args.auto_fit and (args.scale is not None or args.offset is not None):
        parser.error("give either --auto-fit or --scale/--offset, not both")
    scale = 1.0
    if args.scale is not None:
        if not (0.0 < args.scale <= 8.0):
            parser.error("--scale must be more than 0 and at most 8")
        scale = args.scale
    offset = (0.0, 0.0, 0.0)
    if args.offset is not None:
        try:
            parts = tuple(float(part) for part in args.offset.split(","))
        except ValueError:
            parts = ()
        if len(parts) != 3 or not all(math.isfinite(value) for value in parts):
            parser.error("--offset takes three numbers x,y,z, e.g. --offset 0,3,4")
        offset = parts

    try:
        archive_path = find_archive(args.o2r, required=not args.list)
        out = args.out or (archive_path.parent / "mods" / MOD_FILE if archive_path else ROOT / "mods" / MOD_FILE)
        if args.list:
            names = None
            if archive_path:
                with zipfile.ZipFile(archive_path, "r") as archive:
                    names = set(archive.namelist())
            for ship in sorted(SHIPS):
                source, what, ship_scale, ship_offset = SHIPS[ship]
                state = "" if names is None or source in names else "  (not in this sf64.o2r)"
                print(f"{ship:18} {what}{state}")
                print(f"{'':18} from {source}, scale {ship_scale}, offset {ship_offset}")
            print("slots (--slot):")
            for slot in sorted(SLOTS):
                spec = SLOTS[slot]
                state = "" if names is None or spec["bodies"][0] in names else "  (not in this sf64.o2r)"
                print(f"{slot:18} {spec['title']}{state}")
                print(f"{'':18} from {', '.join(spec['bodies'])}")
            if archive_path:
                print(f"archive: {archive_path}")
            return 0
        if args.remove:
            if out.exists():
                out.unlink()
                print(f"ship_swap: removed {out}")
            else:
                print(f"ship_swap: nothing to remove at {out}")
            return 0
        if args.model:
            model = read_model(args.model)
            dl_name = model_display_list(model, args.model_dl)
            spec = SLOTS[args.slot]
            title = f"your model {dl_name} in place of {spec['title']}"
            with zipfile.ZipFile(archive_path, "r") as archive:
                report = compile_swap(archive, model, dl_name, scale, offset, args.auto_fit, report_only=args.info,
                                      slot=args.slot)
            if args.info:
                print_info(report, title, out)
                emit_preview(args.preview, report)
                return 0
            write_archive(out, report["resources"])
            count = len(report["vertices"])
            target = ", ".join(report["bodies"])
            fit = f", fitted to {spec['fit']}" if report["auto_fit"] else ""
            hidden = f", limbs hidden: {', '.join(report['hidden'])}" if report["hidden"] else ""
            print(f"ship_swap: {title} -> {out}")
            print(f"  {dl_name} -> {target}, {len(report['resources'])} entries, {count} vertex list"
                  f"{'s' if count != 1 else ''} copied and moved, {report['copied']} textures or light sets copied, "
                  f"scale {report['scale']:g}, offset {report['offset']}{fit}{hidden}")
            print_notes(report)
            print("  restart the game or start a level again to see it; remove with --remove")
            emit_preview(args.preview, report)
            return 0
        source, what, ship_scale, ship_offset = SHIPS[args.ship]
        title = f"{what} in place of the Arwing"
        with zipfile.ZipFile(archive_path, "r") as archive:
            if source not in archive.namelist():
                raise SwapError(f"{source} is not in this sf64.o2r; is it a full US 1.0/1.1 archive?")
            report = compile_swap(archive, None, source, ship_scale, ship_offset, False, report_only=args.info)
        if args.info:
            print_info(report, title, out)
            emit_preview(args.preview, report)
            return 0
        write_archive(out, report["resources"])
        print(f"ship_swap: {title} -> {out}")
        print(f"  {source} -> {BODY_DL}, {len(report['resources'])} entries, {len(report['vertices'])} vertex lists "
              f"copied and moved, limbs hidden: {', '.join(report['hidden'])}")
        print("  restart the game or start a level again to see it; remove with --remove")
        emit_preview(args.preview, report)
        return 0
    except (SwapError, zipfile.BadZipFile, OSError) as error:
        print(f"ship_swap: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
