#!/usr/bin/env python3
"""Tests of tools/coop/ship_swap.py on a made-up sf64.o2r (no ROM, no game, a few KB in a temp folder).

Builds the smallest archive that has what the tool reads: the Arwing body list, a wing list, the two damaged-wing lists,
the skeleton and three limbs, one single-list ship (Star Wolf's standard ship) with its vertex list, and Katt's ship.
Then runs the tool as a person would and reads what it wrote back:

- the archive holds the body list under ast_arwing/aAwBodyDL (same length and prefix, its marker named for its new
  entry, each vertex reference now the hash of a moved copy under ast_arwing/shipswap_*);
- every moved vertex is the source vertex turned into the Arwing's model space: (z*scale + offset.z + 62, x*scale +
  offset.x, y*scale + offset.y), and the texture coordinates, flag and colour are the source's;
- only the limb that drew the body keeps a display list: root and wing limbs have none, and the two damaged-wing lists
  draw nothing and end (the template's end command);
- the same ship twice gives the same bytes; --remove deletes the file and is happy the second time; --list names every
  ship; a missing ship and a vertex too big for 16 bits each exit 2 with one line.

Then the same for your own model (--model): a made-up model archive (one display list, its vertex list, two textures
and a light set) and the same model as a folder of files. The body list comes from the model, its vertex references
move, texture and light references stay as they are and their resources are copied into the mod archive under the
model's names. The model's default placement is scale 1, offset 0,0,0, and --scale and --offset move it.

Then display list calls and matrices in a model: a called list is copied under ast_arwing/shipswap_*, its marker and
the caller's call hash name the new entry, and a call to a list in sf64.o2r is left alone (refused under a matrix).
A modelview matrix (push, load, multiply; pop) acts on the vertex loads that follow it and is replaced by no-ops: a
vertex is turned by the matrix, then scale and offset, then the Arwing pose. A push in a called list stays for the
caller's pop. A branch call, a missing list, a loop, a projection matrix, a missing matrix, a pop without a push, a
non-matrix entry and a matrix that is not 128 bytes of floats each exit 2 with one line.

Then --auto-fit (width into 96, length into 133, centred on the Arwing body box) and --info (box, placement and every
referenced resource; writes nothing; a missing texture is listed as MISSING instead of failing).

Then triangles (G_TRI1 0xBF, G_TRI2 0xB1) and --preview: parsed triangles and their placed corners; --preview writes a
PNG (checked as a valid 8-bit RGB PNG with a CRC per chunk) of the placed model and the Arwing body box, filled
triangles when the model has them and dots otherwise, with --info still writing no mod archive.

Then XML display lists and vertex lists: a model whose entries are XML text (<DisplayList Version="0">,
<Vertex Version="0">) names its resources by file path (LoadVertices, SetTextureImage, CallDisplayList, Matrix
Path="..."). A path is looked up in the model archive first, then in sf64.o2r; the XML list stays XML in the mod
(its Path attributes renamed to the moved vertex list and the copied sub-list, its Matrix elements removed, an
EndDisplayList added when missing), and an XML vertex list is written as a binary vertex list. A binary list calling
an XML list works the same way. A JumpToDisplayList, a path found in neither, a segmented address (>0x...), a Version
other than 0, a DisplayList entry where a vertex list belongs, and an XML texture path found in neither each exit 2
with one line; --info lists an XML texture path found in neither as MISSING.

Then slots (--slot wingmen, landmaster, bluemarine) on a made-up archive that also has the wingmen's ships (Bill and
Katt), the Landmaster and its cannon and the Blue Marine's body and four parts. The model's list takes the slot's body
entry (both wingmen get it, each with its own marker), the slot's other lists are emptied to a marker and an end, the
Arwing's limbs and damaged-wing lists are not touched, vertices stay in the slot's own space (no Arwing pose) and
--auto-fit fits the slot's box; --ship with a slot other than the Arwing and --slot nope exit 2.

Then the enemy ship and boss slots (venom-fighter, venom-fighter2, venom-fighter3, attacker, attacker2, attacker3,
starwolf, starwolf-upgraded, boss-crusher, boss-katina-base, boss-fortuna-base, boss-bolse-base): the model goes to
the slot's body list under its own prefix folder, the slot's other lists (the destroyed Katina base, the Fortuna
base's second list, the Bolse base's pieces) are emptied, vertices stay as they are, --auto-fit fits the slot's box,
--info counts the entries, and a body list missing from the archive exits 2.

Then model files (--model ship.obj, ship.gltf, ship.glb): an OBJ file with an MTL (Kd colour, map_Kd PNG) and texture
coordinates (v flipped), a glTF file with an external .bin and PNG, and the same as a .glb with the PNG inside the
binary. The mesh becomes one binary list and vertex lists under shipswap_model/* (longest side 100 units, u,v 0..1 to
5-bit texture coordinates), each PNG becomes an OTEX version 1 RGBA32 image texture copied into the mod, and the list
binds it with the F3DEX tile commands. PNG reading covers the five filters, grey, RGB, grey+alpha, palette with tRNS
and 16-bit; a non-PNG, an interlaced picture, a bad filter, a palette without PLTE, odd sizes (not power of two) and
an unknown model file each exit 2 with one line.

Then XML elements: LightColor (N 1 to 8, numeric Col), LoadTextureBlock (a texture path like SetTextureImage) and the
other elements the game's XML reader knows stay as they are; an unknown element stays and the run prints a note; a
model entry nothing uses is named in a note; a bad LightColor and CullDisplayList each exit 2 with one line.

Exit code 0 on PASS (prints the count), 1 otherwise.
"""
import json
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import ship_swap as ship_swap  # noqa: E402

TOOL = HERE / "ship_swap.py"
DL_TYPE, VTX_TYPE, SKEL_TYPE, LIMB_TYPE, MTX_TYPE = (ship_swap.DL_TYPE, ship_swap.VTX_TYPE, ship_swap.SKEL_TYPE,
                                                     ship_swap.LIMB_TYPE, ship_swap.MTX_TYPE)
BODY = ship_swap.BODY_DL
SKELETON = ship_swap.SKELETON
WOLF = "ast_star_wolf/aStarWolfStandardShipDL"
WOLF_VTX = "ast_star_wolf/ast_star_wolf_seg15_vtx_10110"
KATT = "ast_allies/aKattShipDL"
KATT_VTX = "ast_allies/aKattShip_vtx_100"
BILL = "ast_allies/aBillShipDL"
BILL_VTX = "ast_allies/aBillShip_vtx_101"
LANDMASTER = "ast_landmaster/aLandmasterModelDL"
LANDMASTER_VTX = "ast_landmaster/aLandmasterModel_vtx_100"
LANDMASTER_CANON = "ast_landmaster/aLandmasterCanonDL"
BM_BODY = "ast_blue_marine/D_blue_marine_3000C70"
BM_VTX = "ast_blue_marine/D_blue_marine_vtx_100"
BM_EMPTY = ("ast_blue_marine/D_blue_marine_3006DE0", "ast_blue_marine/D_blue_marine_3006C70",
            "ast_blue_marine/D_blue_marine_3000AF0", "ast_blue_marine/D_blue_marine_3006AF0")
ENEMY_SLOTS = {
    "venom-fighter": ("ast_enmy_planet/aVenomFighter1DL", ()),
    "venom-fighter2": ("ast_enmy_planet/aVenomFighter2DL", ()),
    "venom-fighter3": ("ast_enmy_space/aVenomFighter3DL", ()),
    "attacker": ("ast_enmy_space/aAttacker1DL", ()),
    "attacker2": ("ast_enmy_space/aAttacker2DL", ()),
    "attacker3": ("ast_enmy_space/aAttacker3DL", ()),
    "starwolf": (WOLF, ()),
    "starwolf-upgraded": ("ast_star_wolf/aStarWolfUpgradedShipDL", ()),
    "boss-crusher": ("ast_meteo/aMeCrusherDL", ()),
    "boss-katina-base": ("ast_katina/aKaFLBaseDL", ("ast_katina/aKaFLBaseDestroyedDL",)),
    "boss-fortuna-base": ("ast_fortuna/aFoBaseDL2", ("ast_fortuna/aFoBaseDL1",)),
    "boss-bolse-base": ("ast_bolse/D_BO_6002020", ("ast_bolse/D_BO_600BF30",)),
}
WING = "ast_arwing/aAwRightWingDL"
WING_LIMB = "ast_arwing/D_arwing_3016610_limb_2"
LIMBS = ["ast_arwing/D_arwing_3016610_limb_0", "ast_arwing/D_arwing_3016610_limb_1", WING_LIMB]
VERTEX_TUPLES = [(100, -60, -50, 1, 32, 64, 10, 20, 30, 255),
                 (-84, 41, 62, 0, -16, 96, 40, 50, 60, 128),
                 (7, -3, 11, 0, 0, 0, 70, 80, 90, 200)]


def header(kind, version=0):
    out = bytearray(0x40)
    struct.pack_into("<I", out, 4, kind)
    struct.pack_into("<I", out, 8, version)
    struct.pack_into("<Q", out, 12, 0xDEADBEEFDEADBEEF)
    return bytes(out)


def make_limb(dlist):
    out = header(LIMB_TYPE) + struct.pack("<Q", ship_swap.crc64(dlist) if dlist else 0)
    out += struct.pack("<fff", 1.0, 2.0, 3.0) + struct.pack("<hhh", 4, 5, 6) + struct.pack("<QQ", 0, 0)
    assert len(out) == 0x40 + 42, len(out)
    return out


def make_skeleton(limbs):
    out = header(SKEL_TYPE) + struct.pack("<I", len(limbs))
    for limb in limbs:
        out += struct.pack("<Q", ship_swap.crc64(limb))
    return out


def make_vtx(points):
    out = header(VTX_TYPE) + struct.pack("<I", len(points))
    for point in points:
        out += struct.pack("<hhhHhhBBBB", *point)
    return out


def make_matrix(values):
    """A 4x4 row-vector matrix as Starship's GBI_FLOATS build reads it: 16 floats."""
    return header(MTX_TYPE) + struct.pack("<16f", *values)


def translate(x, y, z):
    return [1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, x, y, z, 1.0]


def hash_command(opcode, ref_name, w0=0):
    ref = ship_swap.crc64(ref_name)
    return struct.pack("<IIII", (opcode << 24) | w0, 0, ref >> 32, ref & 0xFFFFFFFF)


def cmd_vtx(name, count, first=0):
    return hash_command(0x32, name, (count << 12) | ((first + count) << 1))


def cmd_mtx(name, flags):
    return hash_command(0x36, name, (flags << 16) | 64)


def cmd_call(name, flags=0):
    return hash_command(0x31, name, flags << 16)


def cmd_tex(name):
    return hash_command(0x20, name)


def cmd_lights(name):
    return hash_command(0x42, name)


def cmd_pop():
    return struct.pack("<II", 0xBD << 24, 0)


def cmd_raw(opcode):
    return struct.pack("<II", opcode << 24, 0)


def cmd_tri1(a, b, c):
    return struct.pack("<II", 0xBF << 24, (a << 17) | (b << 9) | (c << 1))


def cmd_tri2(a, b, c, d, e, f):
    return struct.pack("<II", (0xB1 << 24) | (a << 17) | (b << 9) | (c << 1), (d << 17) | (e << 9) | (f << 1))


def make_dl(marker_name, *parts, end_opcode=0xB8):
    """A binary display list as Torch writes one: header, GBI 2, padding, marker, the commands given, end."""
    out = bytearray(bytes([0x02]) + b"\xff" * 7)
    own = ship_swap.crc64(marker_name)
    out += struct.pack("<IIII", 0x33 << 24, 0xBEEFBEEF, own >> 32, own & 0xFFFFFFFF)
    for part in parts:
        out += part
    out += struct.pack("<II", end_opcode << 24, 0)
    return header(DL_TYPE) + bytes(out)


def xml_text(tag, *children, version="0"):
    attr = f' Version="{version}"' if version is not None else ""
    return (f"<{tag}{attr}>" + "".join(children) + f"</{tag}>").encode("utf-8")


def xml_vtx(points):
    """An XML vertex list as libultraship's XML Vertex reader reads it: <Vtx X Y Z S T R G B A/>, flag 0."""
    rows = []
    for x, y, z, _flag, s, t, r, g, b, a in points:
        rows.append(f'<Vtx X="{x}" Y="{y}" Z="{z}" S="{s}" T="{t}" R="{r}" G="{g}" B="{b}" A="{a}"/>')
    return xml_text("Vertex", *rows)


def write_zip(path, entries):
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as archive:
        for name, data in entries.items():
            archive.writestr(name, data)


def make_archive(path, wolf_vtx=WOLF_VTX, wolf_points=VERTEX_TUPLES, wolf_extra=()):
    entries = {
        WOLF: make_dl(WOLF, cmd_vtx(wolf_vtx, len(wolf_points)), cmd_vtx(wolf_vtx, 1, 1), *wolf_extra),
        wolf_vtx: make_vtx(wolf_points),
        KATT: make_dl(KATT, cmd_vtx(KATT_VTX, 3), cmd_tex(WOLF)),
        KATT_VTX: make_vtx(VERTEX_TUPLES),
        BODY: make_dl(BODY, cmd_vtx(WOLF_VTX, 2)),
        WING: make_dl(WING),
        WING_LIMB: make_limb(WING),
        LIMBS[0]: make_limb(None),
        LIMBS[1]: make_limb(BODY),
        SKELETON: make_skeleton(LIMBS),
    }
    for broken in ship_swap.BROKEN:
        entries[broken] = make_dl(broken)
    write_zip(path, entries)
    return entries


def png_chunk(kind, body):
    return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)


def make_png(width, height, rows, color_type=6, depth=8, filters=None, palette=None, trns=None, interlace=0):
    """A PNG picture from raw scanline bytes (no filter byte), with the filter type given for each row."""
    bpp = max(1, {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[color_type] * depth // 8)
    filters = list(filters) if filters is not None else [0] * height
    raw = bytearray()
    prev = bytes(len(rows[0]))
    for y, row in enumerate(rows):
        f = filters[y]
        line = bytearray()
        for i, value in enumerate(row):
            a = row[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if f == 0:
                pred = 0
            elif f == 1:
                pred = a
            elif f == 2:
                pred = b
            elif f == 3:
                pred = (a + b) >> 1
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pred = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
            else:
                pred = 0
            line.append((value - pred) & 255)
        raw.append(f)
        raw += line
        prev = bytes(row)
    png = b"\x89PNG\r\n\x1a\n" + png_chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, depth, color_type, 0, 0, interlace))
    if palette is not None:
        png += png_chunk(b"PLTE", palette)
    if trns is not None:
        png += png_chunk(b"tRNS", trns)
    return png + png_chunk(b"IDAT", zlib.compress(bytes(raw))) + png_chunk(b"IEND", b"")


def make_slot_archive(path):
    """An archive with the Arwing parts and the parts of every slot (allies, Landmaster, Blue Marine, enemies, bosses)."""
    entries = make_archive(path)
    extra = {
        BILL: make_dl(BILL, cmd_vtx(BILL_VTX, 3), cmd_tex(WOLF)),
        BILL_VTX: make_vtx(VERTEX_TUPLES),
        LANDMASTER: make_dl(LANDMASTER, cmd_vtx(LANDMASTER_VTX, 3)),
        LANDMASTER_VTX: make_vtx(VERTEX_TUPLES),
        LANDMASTER_CANON: make_dl(LANDMASTER_CANON, cmd_vtx(WOLF_VTX, 2)),
        BM_BODY: make_dl(BM_BODY, cmd_vtx(BM_VTX, 3)),
        BM_VTX: make_vtx(VERTEX_TUPLES),
    }
    for name in BM_EMPTY:
        extra[name] = make_dl(name, cmd_vtx(WOLF_VTX, 2))
    for body, empties in ENEMY_SLOTS.values():
        for name in (body, *empties):
            if name not in entries:
                extra[name] = make_dl(name, cmd_vtx(WOLF_VTX, 2))
    entries.update(extra)
    with zipfile.ZipFile(path, "a") as archive:
        for name, data in extra.items():
            archive.writestr(name, data)
    return entries


GLTF_POSITIONS = [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0), (1.0, 1.0, 1.0)]
GLTF_UVS = [(0.0, 0.0), (1.0, 0.0), (0.0, 1.0), (1.0, 1.0), (0.5, 0.5)]
GLTF_INDICES = [0, 1, 2, 0, 2, 3, 2, 4, 3, 0, 3, 4]


def make_gltf_doc(image_png):
    """(glTF JSON document, BIN bytes) of one mesh of 5 vertices, 5 UVs, 12 indices and a PNG picture inside the BIN."""
    data = b"".join(struct.pack("<3f", *p) for p in GLTF_POSITIONS)
    uv_at = len(data)
    data += b"".join(struct.pack("<2f", *uv) for uv in GLTF_UVS)
    idx_at = len(data)
    data += struct.pack(f"<{len(GLTF_INDICES)}H", *GLTF_INDICES)
    img_at = len(data)
    data += image_png
    views = [{"buffer": 0, "byteOffset": 0, "byteLength": uv_at},
             {"buffer": 0, "byteOffset": uv_at, "byteLength": idx_at - uv_at},
             {"buffer": 0, "byteOffset": idx_at, "byteLength": img_at - idx_at},
             {"buffer": 0, "byteOffset": img_at, "byteLength": len(image_png)}]
    accessors = [{"bufferView": 0, "componentType": 5126, "count": len(GLTF_POSITIONS), "type": "VEC3"},
                 {"bufferView": 1, "componentType": 5126, "count": len(GLTF_UVS), "type": "VEC2"},
                 {"bufferView": 2, "componentType": 5123, "count": len(GLTF_INDICES), "type": "SCALAR"}]
    doc = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
           "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "TEXCOORD_0": 1}, "indices": 2, "material": 0}]}],
           "materials": [{"pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 1], "baseColorTexture": {"index": 0}}}],
           "textures": [{"source": 0}], "images": [{"bufferView": 3, "mimeType": "image/png"}],
           "accessors": accessors, "bufferViews": views}
    return doc, data


def make_glb(doc, binary):
    """A .glb file: header, JSON chunk, BIN chunk."""
    text = json.dumps(doc).encode("utf-8")
    text += b" " * ((4 - len(text) % 4) % 4)
    binary += b"\0" * ((4 - len(binary) % 4) % 4)
    body = struct.pack("<II", len(text), 0x4E4F534A) + text + struct.pack("<II", len(binary), 0x004E4942) + binary
    return b"glTF" + struct.pack("<II", 2, 12 + len(body)) + body


def run(*args):
    return subprocess.run([sys.executable, "-I", str(TOOL), *args], capture_output=True, text=True, encoding="utf-8")


def read_png(path):
    """(width, height, rows) of a PNG the tool writes: 8-bit RGB, filter 0 only; checks signature, chunk CRCs, size."""
    data = Path(path).read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    pos, ihdr, idat = 8, None, b""
    while pos < len(data):
        length, kind = struct.unpack_from(">I4s", data, pos)
        body = data[pos + 8:pos + 8 + length]
        crc = struct.unpack_from(">I", data, pos + 8 + length)[0]
        if zlib.crc32(kind + body) & 0xFFFFFFFF != crc:
            raise ValueError(f"bad CRC in {kind}")
        pos += 12 + length
        if kind == b"IHDR":
            ihdr = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            idat += body
        elif kind == b"IEND":
            break
    if ihdr is None or ihdr[2:] != (8, 2, 0, 0, 0):
        raise ValueError(f"not 8-bit RGB: {ihdr}")
    width, height = ihdr[0], ihdr[1]
    raw = zlib.decompress(idat)
    if len(raw) != height * (1 + width * 3):
        raise ValueError("wrong image data length")
    rows = []
    for y in range(height):
        start = y * (1 + width * 3)
        if raw[start] != 0:
            raise ValueError("unexpected filter")
        row = raw[start + 1:start + 1 + width * 3]
        rows.append([tuple(row[i:i + 3]) for i in range(0, len(row), 3)])
    return width, height, rows


def main():
    checks = 0

    def check(condition, message):
        nonlocal checks
        checks += 1
        if not condition:
            raise AssertionError(message)

    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        archive = folder / "fake.o2r"
        entries = make_archive(archive)
        out = folder / "mods" / "ship-swap.o2r"

        result = run("--list", "--o2r", str(archive))
        check(result.returncode == 0, result.stderr)
        for ship in ("starwolf", "venom-fighter", "katt", "versus-arwing"):
            check(f"{ship}" in result.stdout and ship in ship_swap.SHIPS, f"--list misses {ship}: {result.stdout}")
        check("not in this sf64.o2r" in result.stdout, "--list does not say which ships are absent")

        # ---- a ship already in sf64.o2r ----
        result = run("--ship", "starwolf", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0, result.stderr)
        check(out.is_file(), "no archive written")
        with zipfile.ZipFile(out) as built:
            names = set(built.namelist())
            renamed = "ast_arwing/shipswap_" + WOLF_VTX.replace("/", "_")
            expected = {BODY, renamed, WING_LIMB, *ship_swap.BROKEN}
            check(names == expected, f"entries {sorted(names)} != {sorted(expected)}")
            moved = built.read(renamed)
            body = built.read(BODY)
            limb = built.read(WING_LIMB)
            broken = built.read(ship_swap.BROKEN[0])

        source = entries[WOLF]
        check(len(body) == len(source), f"body length {len(body)} != {len(source)}")
        check(body[:0x48] == source[:0x48], "body prefix changed")
        marker = struct.unpack_from("<II", source, 0x48 + 8)
        check(struct.unpack_from("<II", body, 0x48 + 8) == ((ship_swap.crc64(BODY) >> 32), ship_swap.crc64(BODY) & 0xFFFFFFFF),
              "marker is not the body entry's hash")
        check(marker != struct.unpack_from("<II", body, 0x48 + 8), "marker hash unchanged")
        new_hash = ship_swap.crc64(renamed)
        at = 0x48 + 24  # the first vertex command's hash words, after the marker
        for _ in range(2):
            got = struct.unpack_from("<II", body, at)
            check(got == (new_hash >> 32, new_hash & 0xFFFFFFFF), f"vertex hash at {at:#x} is {got}")
            at += 16
        check(body[-8:] == source[-8:], "body does not end the way the source did")

        scale, (ox, oy, oz) = ship_swap.SHIPS["starwolf"][2], ship_swap.SHIPS["starwolf"][3]
        check(len(moved) == 0x40 + 4 + 16 * len(VERTEX_TUPLES), "moved vertex list size")
        check(struct.unpack_from("<I", moved, 4)[0] == VTX_TYPE and struct.unpack_from("<I", moved, 0x40)[0] == len(VERTEX_TUPLES),
              "moved list is not a vertex resource of the same count")
        for i, (x, y, z, flag, tc0, tc1, r, g, b, a) in enumerate(VERTEX_TUPLES):
            want = (round(z * scale + oz + 62.0), round(x * scale + ox), round(y * scale + oy))
            got = struct.unpack_from("<hhhHhhBBBB", moved, 0x44 + 16 * i)
            check(got[:3] == want, f"vertex {i}: {got[:3]} != {want}")
            check(got[3:] == (flag, tc0, tc1, r, g, b, a), f"vertex {i} lost its flag, texture coordinates or colour")

        check(limb == entries[WING_LIMB][:0x40] + b"\0" * 8 + entries[WING_LIMB][0x48:], "wing limb is not the source limb with no list")
        check(struct.unpack_from("<Q", limb, 0x40)[0] == 0, "wing limb still names a list")

        parsed = ship_swap.parse_display_list(broken, ship_swap.BROKEN[0])
        check(parsed["vertices"] == [] and parsed["refs"] == [] and parsed["calls"] == [] and parsed["matrices"] == [],
              "damaged-wing list is not empty")
        check(len(broken) == 0x48 + 16 + 8, f"damaged-wing list length {len(broken)}")
        check(broken[0x40] == 0x02 and broken[0x48:0x4C] == struct.pack("<I", 0x33 << 24), "damaged-wing list does not start with its marker")
        check(parsed["end"] == (0xB8000000, 0), f"damaged-wing end command {parsed['end']}")
        check(parsed["marker"] == 0x48 + 8, f"damaged-wing marker offset {parsed['marker']}")
        own = ship_swap.crc64(ship_swap.BROKEN[0])
        check(struct.unpack_from("<II", broken, 0x48 + 8) == (own >> 32, own & 0xFFFFFFFF), "damaged-wing marker")

        first = out.read_bytes()
        check(run("--ship", "starwolf", "--o2r", str(archive), "--out", str(out)).returncode == 0, "second build failed")
        check(out.read_bytes() == first, "the same ship gave different bytes")
        result = run("--remove", "--out", str(out))
        check(result.returncode == 0 and "removed" in result.stdout and not out.exists(), f"--remove: {result.stdout} {result.stderr}")
        result = run("--remove", "--out", str(out))
        check(result.returncode == 0 and "nothing to remove" in result.stdout, f"second --remove: {result.stdout}")

        result = run("--ship", "bill", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 2 and "not in this sf64.o2r" in result.stderr, f"missing ship: {result.returncode} {result.stderr}")
        try:
            ship_swap.moved_vertices(make_vtx([(4000, 0, 0, 0, 0, 0, 0, 0, 0, 0)]), 10.0, (0.0, 0.0, 0.0), "big")
            check(False, "a vertex past the 16-bit range was accepted")
        except ship_swap.SwapError as error:
            check("16-bit" in str(error), f"big vertex message: {error}")
        result = run("--ship", "starwolf", "--o2r", str(folder / "nope.o2r"), "--out", str(out))
        check(result.returncode == 2 and "no file at" in result.stderr, f"no archive: {result.returncode} {result.stderr}")
        result = run("--o2r", str(archive))
        check(result.returncode == 2, "no action accepted")
        check(not out.exists(), "a refused run left an archive")

        # A ship of sf64.o2r whose list sets a matrix: the matrix is read and replaced by no-ops; vertices before
        # that command do not get the matrix; the matrix entry is not copied into the mod archive.
        mat_archive = folder / "ship-matrix.o2r"
        make_archive(mat_archive, wolf_extra=(cmd_mtx("ast_star_wolf/m", 0x06),))
        with zipfile.ZipFile(mat_archive, "a") as z:
            z.writestr("ast_star_wolf/m", make_matrix(translate(10.0, 20.0, 30.0)))
        result = run("--ship", "starwolf", "--o2r", str(mat_archive), "--out", str(out))
        check(result.returncode == 0, result.stderr)
        with zipfile.ZipFile(out) as built:
            check("ast_star_wolf/m" not in built.namelist(), "a matrix of a built-in ship was copied")
            body = built.read(BODY)
            moved = built.read(renamed)
        check(struct.unpack_from("<IIII", body, 0x78) == (0xC0000000, 0, 0xC0000000, 0), "matrix command is not two no-ops")
        got = struct.unpack_from("<hhh", moved, 0x44)
        want = (round(-50 * scale + oz + 62.0), round(100 * scale + ox), round(-60 * scale + oy))
        check(got == want, f"vertex before the matrix: {got} != {want}")
        out.unlink()

        # A ship of sf64.o2r that calls a list in sf64.o2r, with no matrix on top: the call stays as it is; nothing
        # called from sf64.o2r is copied.
        call_archive = folder / "ship-call.o2r"
        make_archive(call_archive, wolf_extra=(cmd_call(WING),))
        result = run("--ship", "starwolf", "--o2r", str(call_archive), "--out", str(out))
        check(result.returncode == 0, result.stderr)
        with zipfile.ZipFile(out) as built:
            body = built.read(BODY)
            check(WING not in built.namelist(), "a called sf64.o2r list was copied for a ship")
        check(struct.unpack_from("<II", body, 0x78 + 8) == ((ship_swap.crc64(WING) >> 32), ship_swap.crc64(WING) & 0xFFFFFFFF),
              "call hash to a sf64.o2r list changed")
        out.unlink()

        # ---- your own model in the mod format ----
        model_entries = {
            "myship/ship_dl": make_dl("myship/ship_dl", cmd_vtx("myship/ship_vtx", 3), cmd_vtx("myship/ship_vtx", 1, 1),
                                      cmd_tex("myship/ship_tex"), cmd_tex("myship/ship_tex2"), cmd_lights("myship/ship_lights")),
            "myship/ship_vtx": make_vtx(VERTEX_TUPLES),
            "myship/ship_tex": b"TEXTURE-A",
            "myship/ship_tex2": b"TEXTURE-B",
            "myship/ship_lights": b"LIGHTS",
        }
        model = folder / "myship.o2r"
        write_zip(model, model_entries)
        result = run("--model", str(model), "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0, result.stderr)
        check("your model myship/ship_dl" in result.stdout and "1 vertex list copied and moved" in result.stdout
              and "3 textures or light sets copied" in result.stdout, f"model output: {result.stdout}")
        check("scale 1, offset (0.0, 0.0, 0.0)" in result.stdout, f"model placement output: {result.stdout}")
        renamed = "ast_arwing/shipswap_myship_ship_vtx"
        with zipfile.ZipFile(out) as built:
            names = set(built.namelist())
            expected = {BODY, renamed, WING_LIMB, *ship_swap.BROKEN, "myship/ship_tex", "myship/ship_tex2", "myship/ship_lights"}
            check(names == expected, f"model entries {sorted(names)} != {sorted(expected)}")
            body = built.read(BODY)
            moved = built.read(renamed)
            for texture in ("myship/ship_tex", "myship/ship_tex2", "myship/ship_lights"):
                check(built.read(texture) == model_entries[texture], f"{texture} changed")
        source = model_entries["myship/ship_dl"]
        check(len(body) == len(source) and body[:0x48] == source[:0x48], "model body length or prefix")
        own = ship_swap.crc64(BODY)
        check(struct.unpack_from("<II", body, 0x48 + 8) == (own >> 32, own & 0xFFFFFFFF), "model body marker")
        new_hash = ship_swap.crc64(renamed)
        at = 0x48 + 24
        for _ in range(2):
            check(struct.unpack_from("<II", body, at) == (new_hash >> 32, new_hash & 0xFFFFFFFF), f"model vertex hash at {at:#x}")
            at += 16
        for opcode, name in ((0x20, "myship/ship_tex"), (0x20, "myship/ship_tex2"), (0x42, "myship/ship_lights")):
            ref = ship_swap.crc64(name)
            check(struct.unpack_from("<II", body, at) == (ref >> 32, ref & 0xFFFFFFFF), f"model {name} hash moved")
            check(struct.unpack_from("<I", body, at - 8)[0] >> 24 == opcode, f"model {name} opcode changed")
            at += 16
        check(body[-8:] == source[-8:], "model body end command")
        check(moved == ship_swap.moved_vertices(model_entries["myship/ship_vtx"], 1.0, (0.0, 0.0, 0.0), "v"), "model vertices default")
        check(struct.unpack_from("<hhh", moved, 0x44) == (12, 100, -60), "model first vertex is not at (z+62, x, y)")
        model_first = out.read_bytes()

        model_folder = folder / "myship-folder"
        for name, data in model_entries.items():
            (model_folder / name).parent.mkdir(parents=True, exist_ok=True)
            (model_folder / name).write_bytes(data)
        result = run("--model", str(model_folder), "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0, result.stderr)
        check(out.read_bytes() == model_first, "the folder model gave other bytes than the archive model")

        result = run("--model", str(model), "--scale", "0.5", "--offset", "1,2,3", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0, result.stderr)
        check("scale 0.5, offset (1.0, 2.0, 3.0)" in result.stdout, f"scale/offset output: {result.stdout}")
        with zipfile.ZipFile(out) as built:
            moved = built.read(renamed)
        want = (round(-50 * 0.5 + 3 + 62.0), round(100 * 0.5 + 1), round(-60 * 0.5 + 2))
        got = struct.unpack_from("<hhh", moved, 0x44)
        check(got == want, f"scaled vertex {got} != {want}")
        kept = struct.unpack_from("<HhhBBBB", moved, 0x44 + 6)
        check(kept == (1, 32, 64, 10, 20, 30, 255), f"scaled vertex lost its flag, texture coordinates or colour: {kept}")

        # A model with two display lists: --model-dl picks one; the other can use a vertex list from sf64.o2r.
        two = folder / "two.o2r"
        write_zip(two, {
            "myship/ship_dl": model_entries["myship/ship_dl"],
            "myship/other_dl": make_dl("myship/other_dl", cmd_vtx(WOLF_VTX, 3)),
            "myship/ship_vtx": model_entries["myship/ship_vtx"],
            "myship/ship_tex": model_entries["myship/ship_tex"],
            "myship/ship_tex2": model_entries["myship/ship_tex2"],
            "myship/ship_lights": model_entries["myship/ship_lights"],
        })
        result = run("--model", str(two), "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 2 and "pick one with --model-dl" in result.stderr
              and "myship/ship_dl" in result.stderr and "myship/other_dl" in result.stderr, f"two lists: {result.stderr}")
        result = run("--model", str(two), "--model-dl", "myship/ship_dl", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0 and out.read_bytes() == model_first, f"--model-dl first: {result.stderr}")
        result = run("--model", str(two), "--model-dl", "myship/other_dl", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0, result.stderr)
        wolf_moved = "ast_arwing/shipswap_" + WOLF_VTX.replace("/", "_")
        with zipfile.ZipFile(out) as built:
            names = set(built.namelist())
            check(names == {BODY, wolf_moved, WING_LIMB, *ship_swap.BROKEN}, f"other list entries {sorted(names)}")
            moved = built.read(wolf_moved)
        want = (round(-50 * 1.0 + 62.0), round(100 * 1.0), round(-60 * 1.0))
        got = struct.unpack_from("<hhh", moved, 0x44)
        check(got == want, f"vertex from sf64.o2r: {got} != {want}")
        result = run("--model", str(two), "--model-dl", "nope", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 2 and "no entry named nope" in result.stderr, f"bad --model-dl: {result.stderr}")
        result = run("--model", str(two), "--model-dl", "myship/ship_vtx", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 2 and "is not a display list" in result.stderr, f"vtx as --model-dl: {result.stderr}")
        result = run("--model", str(two), "--model-dl", "MYSHIP/SHIP_DL", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0, f"--model-dl in other case: {result.stderr}")
        out.unlink()

        # ---- display list calls and matrices in a model ----
        rot = [0.0, 1.0, 0.0, 0.0, -1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 10.0, 20.0, 30.0, 1.0]  # Z +90, + (10, 20, 30)
        mtx_entries = {
            "mymtx/ship_dl": make_dl("mymtx/ship_dl", cmd_mtx("mymtx/rot", 0x06), cmd_vtx("mymtx/ship_vtx", 3),
                                     cmd_pop(), cmd_vtx("mymtx/ship_vtx", 3)),
            "mymtx/ship_vtx": make_vtx(VERTEX_TUPLES),
            "mymtx/rot": make_matrix(rot),
        }
        mtx_model = folder / "mymtx.o2r"
        write_zip(mtx_model, mtx_entries)
        result = run("--model", str(mtx_model), "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0, result.stderr)
        check("2 vertex lists copied and moved" in result.stdout, f"matrix model output: {result.stdout}")
        first_vtx = "ast_arwing/shipswap_mymtx_ship_vtx"
        second_vtx = first_vtx + "_2"
        with zipfile.ZipFile(out) as built:
            names = set(built.namelist())
            check(names == {BODY, first_vtx, second_vtx, WING_LIMB, *ship_swap.BROKEN},
                  f"matrix model entries {sorted(names)}")
            body = built.read(BODY)
            moved1, moved2 = built.read(first_vtx), built.read(second_vtx)
        source = mtx_entries["mymtx/ship_dl"]
        check(len(body) == len(source) and body[:0x48] == source[:0x48], "matrix model body length or prefix")
        check(struct.unpack_from("<IIII", body, 0x58) == (0xC0000000, 0, 0xC0000000, 0), "matrix command is not two no-ops")
        check(struct.unpack_from("<II", body, 0x58 + 16 + 16) == (0xC0000000, 0), "pop command is not a no-op")
        h1, h2 = ship_swap.crc64(first_vtx), ship_swap.crc64(second_vtx)
        check(struct.unpack_from("<II", body, 0x58 + 16 + 8) == (h1 >> 32, h1 & 0xFFFFFFFF), "first vertex hash after the matrix")
        check(struct.unpack_from("<II", body, 0x88) == (h2 >> 32, h2 & 0xFFFFFFFF), "second vertex hash after the pop")
        check(struct.unpack_from("<hhh", moved1, 0x44) == (42, 70, 120), f"vertex under the matrix: {struct.unpack_from('<hhh', moved1, 0x44)}")
        check(moved1[0x44 + 6:0x44 + 16] == moved2[0x44 + 6:0x44 + 16], "matrix vertex lost its flag, texture coordinates or colour")
        check(struct.unpack_from("<hhh", moved2, 0x44) == (12, 100, -60), f"vertex after the pop: {struct.unpack_from('<hhh', moved2, 0x44)}")
        check(moved1 == ship_swap.moved_vertices(mtx_entries["mymtx/ship_vtx"], 1.0, (0.0, 0.0, 0.0), "v",
                                                 matrix=tuple(tuple(rot[i * 4:i * 4 + 4]) for i in range(4))), "moved_vertices with a matrix")
        out.unlink()

        # A called list of the model: copied under a new name; its push stays for the caller's pop; parent vertices
        # after the pop are not moved by the called list's matrix; the matrix entry is not copied.
        calls_entries = {
            "mycalls/main_dl": make_dl("mycalls/main_dl", cmd_call("mycalls/parts_dl"), cmd_pop(),
                                       cmd_vtx("mycalls/body_vtx", 3)),
            "mycalls/parts_dl": make_dl("mycalls/parts_dl", cmd_mtx("mycalls/up", 0x06), cmd_vtx("mycalls/part_vtx", 3)),
            "mycalls/up": make_matrix(translate(0.0, 0.0, 10.0)),
            "mycalls/body_vtx": make_vtx(VERTEX_TUPLES),
            "mycalls/part_vtx": make_vtx(VERTEX_TUPLES),
        }
        calls_model = folder / "mycalls.o2r"
        write_zip(calls_model, calls_entries)
        result = run("--model", str(calls_model), "--model-dl", "mycalls/main_dl", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0, result.stderr)
        sub_dl = "ast_arwing/shipswap_mycalls_parts_dl"
        body_vtx, part_vtx = "ast_arwing/shipswap_mycalls_body_vtx", "ast_arwing/shipswap_mycalls_part_vtx"
        with zipfile.ZipFile(out) as built:
            names = set(built.namelist())
            check(names == {BODY, sub_dl, body_vtx, part_vtx, WING_LIMB, *ship_swap.BROKEN}, f"call model entries {sorted(names)}")
            body, sub, moved_body, moved_part = built.read(BODY), built.read(sub_dl), built.read(body_vtx), built.read(part_vtx)
        check(struct.unpack_from("<II", body, 0x48 + 16 + 8) == ((ship_swap.crc64(sub_dl) >> 32), ship_swap.crc64(sub_dl) & 0xFFFFFFFF),
              "call hash does not name the copied list")
        check(struct.unpack_from("<II", sub, 0x48 + 8) == ((ship_swap.crc64(sub_dl) >> 32), ship_swap.crc64(sub_dl) & 0xFFFFFFFF),
              "copied list's marker does not name its new entry")
        check(struct.unpack_from("<IIII", sub, 0x48 + 16) == (0xC0000000, 0, 0xC0000000, 0), "called list's matrix is not no-ops")
        check(struct.unpack_from("<II", body, 0x48 + 16 + 16) == (0xC0000000, 0), "caller's pop is not a no-op")
        check(struct.unpack_from("<hhh", moved_part, 0x44) == (22, 100, -60), f"vertex in the called list: {struct.unpack_from('<hhh', moved_part, 0x44)}")
        check(struct.unpack_from("<hhh", moved_body, 0x44) == (12, 100, -60), f"vertex after the pop: {struct.unpack_from('<hhh', moved_body, 0x44)}")
        check("mycalls/up" not in names, "a matrix entry was copied into the mod")
        out.unlink()

        # The same called list twice in the same state: two copied lists, one moved vertex list (shared by both).
        twice = folder / "twice.o2r"
        write_zip(twice, {
            "mycalls/main_dl": make_dl("mycalls/main_dl", cmd_call("mycalls/parts_dl"), cmd_call("mycalls/parts_dl")),
            "mycalls/parts_dl": make_dl("mycalls/parts_dl", cmd_vtx("mycalls/part_vtx", 3)),
            "mycalls/part_vtx": make_vtx(VERTEX_TUPLES),
        })
        result = run("--model", str(twice), "--model-dl", "mycalls/main_dl", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0, result.stderr)
        with zipfile.ZipFile(out) as built:
            names = set(built.namelist())
            check(names == {BODY, "ast_arwing/shipswap_mycalls_parts_dl", "ast_arwing/shipswap_mycalls_parts_dl_2",
                            "ast_arwing/shipswap_mycalls_part_vtx", WING_LIMB, *ship_swap.BROKEN}, f"twice entries {sorted(names)}")
            check("1 vertex list copied and moved" in result.stdout, f"twice output: {result.stdout}")
        out.unlink()

        # ---- what a model may not do ----
        def refuse(entries_dict, fragment, *extra):
            path = folder / ("refuse-" + str(len(list(folder.iterdir()))) + ".o2r")
            write_zip(path, entries_dict)
            res = run("--model", str(path), *extra, "--o2r", str(archive), "--out", str(out))
            check(res.returncode == 2 and fragment in res.stderr, f"expected '{fragment}', got {res.returncode}: {res.stderr}")

        refuse({"m/branch_dl": make_dl("m/branch_dl", cmd_vtx("m/v", 3), cmd_call(WING, flags=0x01)), "m/v": make_vtx(VERTEX_TUPLES)},
               "branch display list call")
        refuse({"m/call_dl": make_dl("m/call_dl", cmd_vtx("m/v", 3), cmd_call("m/nothere")), "m/v": make_vtx(VERTEX_TUPLES)},
               "calls a display list that is in neither")
        refuse({"m/a_dl": make_dl("m/a_dl", cmd_vtx("m/v", 3), cmd_call("m/b_dl")),
                "m/b_dl": make_dl("m/b_dl", cmd_vtx("m/v", 3), cmd_call("m/a_dl")), "m/v": make_vtx(VERTEX_TUPLES)},
               "a loop", "--model-dl", "m/a_dl")
        refuse({"m/p_dl": make_dl("m/p_dl", cmd_vtx("m/v", 3), cmd_mtx("m/m", 0x07)), "m/v": make_vtx(VERTEX_TUPLES),
                "m/m": make_matrix(translate(0.0, 0.0, 1.0))}, "projection matrix")
        refuse({"m/m_dl": make_dl("m/m_dl", cmd_vtx("m/v", 3), cmd_mtx("m/nothere", 0x06)), "m/v": make_vtx(VERTEX_TUPLES)},
               "sets a matrix that is in neither")
        refuse({"m/pop_dl": make_dl("m/pop_dl", cmd_vtx("m/v", 3), cmd_pop()), "m/v": make_vtx(VERTEX_TUPLES)},
               "pops a matrix it did not push")
        refuse({"m/bad_dl": make_dl("m/bad_dl", cmd_vtx("m/v", 3), cmd_mtx("m/v", 0x06)), "m/v": make_vtx(VERTEX_TUPLES)},
               "is not a matrix")
        refuse({"m/small_dl": make_dl("m/small_dl", cmd_vtx("m/v", 3), cmd_mtx("m/m", 0x06)), "m/v": make_vtx(VERTEX_TUPLES),
                "m/m": header(MTX_TYPE) + struct.pack("<16h", *([0] * 16))}, "128")
        refuse({"m/under_dl": make_dl("m/under_dl", cmd_vtx("m/v", 3), cmd_mtx("m/m", 0x06), cmd_call(WING)),
                "m/v": make_vtx(VERTEX_TUPLES), "m/m": make_matrix(translate(1.0, 0.0, 0.0))},
               "from sf64.o2r under a matrix")
        refuse({"m/deep_dl": make_dl("m/deep_dl", cmd_vtx("m/v", 3), *([cmd_mtx("m/m", 0x06)] * 11)),
                "m/v": make_vtx(VERTEX_TUPLES), "m/m": make_matrix(translate(1.0, 0.0, 0.0))}, "pushes more than 10")

        # ---- XML display lists and vertex lists (resources named by file path) ----
        xml_entries = {
            "xmlship/ship_dl": xml_text(
                "DisplayList",
                '<Matrix Path="xmlship/up" Param="G_MTX_PUSH"/>',
                '<LoadVertices Path="xmlship/ship_vtx" Count="2" VertexBufferIndex="0" VertexOffset="1"/>',
                '<Triangle1 V00="0" V01="1" V02="2" Flag0="0"/>',
                '<CallDisplayList Path="xmlship/parts_dl"/>',
                '<SetTextureImage Path="xmlship/tex" Format="G_IM_FMT_RGBA" Size="G_IM_SIZ_16b" Width="32"/>',
                f'<SetTextureImage Path="{WOLF_VTX}" Format="G_IM_FMT_RGBA" Size="G_IM_SIZ_16b" Width="32"/>',
                "<EndDisplayList/>"),
            "xmlship/parts_dl": xml_text(
                "DisplayList",
                '<LoadVertices Path="__OTR__xmlship/ship_vtx" Count="3" VertexBufferIndex="0" VertexOffset="0"/>',
                '<Triangles2 V00="0" V01="1" V02="2" Flag0="0" V10="2" V11="1" V12="0" Flag1="0"/>'),
            "xmlship/ship_vtx": xml_vtx(VERTEX_TUPLES),
            "xmlship/up": make_matrix(translate(0.0, 0.0, 10.0)),
            "xmlship/tex": b"XMLTEX",
        }
        xml_model = folder / "xmlship.o2r"
        write_zip(xml_model, xml_entries)
        result = run("--model", str(xml_model), "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 2 and "pick one with --model-dl" in result.stderr
              and "xmlship/ship_dl" in result.stderr and "xmlship/parts_dl" in result.stderr,
              f"xml two lists: {result.stderr}")
        result = run("--model", str(xml_model), "--model-dl", "xmlship/ship_dl", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0, f"xml model: {result.stderr}")
        check("your model xmlship/ship_dl" in result.stdout and "1 vertex list copied and moved" in result.stdout
              and "1 textures or light sets copied" in result.stdout, f"xml model output: {result.stdout}")
        xml_sub = "ast_arwing/shipswap_xmlship_parts_dl"
        xml_vtx_name = "ast_arwing/shipswap_xmlship_ship_vtx"
        with zipfile.ZipFile(out) as built:
            names = set(built.namelist())
            check(names == {BODY, xml_sub, xml_vtx_name, "xmlship/tex", WING_LIMB, *ship_swap.BROKEN},
                  f"xml model entries {sorted(names)}")
            body_text = built.read(BODY)
            sub_text = built.read(xml_sub)
            moved = built.read(xml_vtx_name)
            check(built.read("xmlship/tex") == b"XMLTEX", "xml model texture changed")
        check("xmlship/up" not in names, "an XML model's matrix was copied into the mod")
        check(body_text.startswith(b"<DisplayList"), f"xml body does not start with <DisplayList: {body_text[:30]}")
        body_root = ship_swap.xml_root(body_text, BODY)
        check(body_root.tag == "DisplayList" and body_root.get("Version") == "0", "xml body root")
        tags = [child.tag for child in body_root]
        check("Matrix" not in tags, f"xml body still has a Matrix element: {tags}")
        check(tags.count("EndDisplayList") == 1 and tags[-1] == "EndDisplayList", f"xml body end: {tags}")
        check(body_root.find("LoadVertices").get("Path") == xml_vtx_name, "xml body vertex path")
        check(body_root.find("CallDisplayList").get("Path") == xml_sub, "xml body call path")
        check([e.get("Path") for e in body_root.findall("SetTextureImage")] == ["xmlship/tex", WOLF_VTX],
              "xml body texture paths changed")
        sub_root = ship_swap.xml_root(sub_text, xml_sub)
        check(sub_root.find("LoadVertices").get("Path") == xml_vtx_name, "xml sub list vertex path")
        sub_tags = [child.tag for child in sub_root]
        check(sub_tags == ["LoadVertices", "Triangles2", "EndDisplayList"], f"xml sub list tags: {sub_tags}")
        check(struct.unpack_from("<I", moved, 4)[0] == VTX_TYPE and struct.unpack_from("<I", moved, 0x40)[0] == 3,
              "xml vertex list is not a binary vertex list of 3 vertices")
        got = struct.unpack_from("<hhhHhhBBBB", moved, 0x44)
        check(got == (22, 100, -60, 0, 32, 64, 10, 20, 30, 255), f"xml moved vertex: {got}")
        out.unlink()
        result = run("--model", str(xml_model), "--model-dl", "xmlship/ship_dl", "--info", "--o2r", str(archive),
                     "--out", str(out))
        check(result.returncode == 0 and not out.exists(), f"xml --info: {result.returncode} {result.stderr}")
        for fragment in ("vertex lists copied and moved: 1 (3 vertices)",
                         "placement: scale 1, offset (0.0, 0.0, 0.0)",
                         "texture xmlship/tex: copied from the model", f"texture {WOLF_VTX}: in sf64.o2r"):
            check(fragment in result.stdout, f"xml --info misses '{fragment}': {result.stdout}")
        prev = folder / "pics" / "xml.png"
        result = run("--model", str(xml_model), "--model-dl", "xmlship/ship_dl", "--preview", str(prev),
                     "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0 and prev.is_file(), f"xml preview: {result.returncode} {result.stderr}")
        width, height, rows = read_png(prev)
        flat = [px for row in rows for px in row]
        check(flat.count(ship_swap.PNG_MODEL) > 100 and flat.count(ship_swap.PNG_BOX) > 100, "xml preview pixels")
        out.unlink()
        prev.unlink()

        # A binary display list calling an XML display list, whose vertex list is XML text too.
        mix_entries = {
            "mix/main_dl": make_dl("mix/main_dl", cmd_call("mix/sub_dl")),
            "mix/sub_dl": b'<DisplayList><LoadVertices Path="mix/vtx" Count="3" VertexBufferIndex="0"/>'
                          b'<Triangle1 V00="0" V01="1" V02="2"/><EndDisplayList/></DisplayList>',
            "mix/vtx": xml_vtx(VERTEX_TUPLES),
        }
        mix_model = folder / "mix.o2r"
        write_zip(mix_model, mix_entries)
        result = run("--model", str(mix_model), "--model-dl", "mix/main_dl", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0, f"mixed model: {result.stderr}")
        mix_sub, mix_vtx = "ast_arwing/shipswap_mix_sub_dl", "ast_arwing/shipswap_mix_vtx"
        with zipfile.ZipFile(out) as built:
            names = set(built.namelist())
            check(names == {BODY, mix_sub, mix_vtx, WING_LIMB, *ship_swap.BROKEN}, f"mixed entries {sorted(names)}")
            body, sub_text, moved = built.read(BODY), built.read(mix_sub), built.read(mix_vtx)
        check(struct.unpack_from("<II", body, 0x48 + 16 + 8) == (ship_swap.crc64(mix_sub) >> 32,
              ship_swap.crc64(mix_sub) & 0xFFFFFFFF), "mixed call hash")
        mix_root = ship_swap.xml_root(sub_text, mix_sub)
        check(mix_root.find("LoadVertices").get("Path") == mix_vtx, "mixed sub list vertex path")
        check(mix_root.find("EndDisplayList") is not None, "mixed sub list end")
        check(struct.unpack_from("<hhh", moved, 0x44) == (12, 100, -60), "mixed moved vertex")
        out.unlink()

        # What an XML model may not do.
        refuse({"x/j_dl": xml_text("DisplayList", '<JumpToDisplayList Path="x/v"/>'), "x/v": xml_vtx(VERTEX_TUPLES)},
               "branch display list call")
        refuse({"x/c_dl": xml_text("DisplayList", '<CallDisplayList Path="x/nothere"/>')},
               "calls a display list that is in neither")
        refuse({"x/v_dl": xml_text("DisplayList", '<LoadVertices Path="x/nothere" Count="1"/>')},
               "names a vertex list that is in neither")
        refuse({"x/m_dl": xml_text("DisplayList", '<LoadVertices Path="x/v" Count="1"/>',
                                       '<Matrix Path="x/nothere" Param="G_MTX_NOPUSH"/>'),
                "x/v": xml_vtx(VERTEX_TUPLES)}, "sets a matrix that is in neither")
        refuse({"x/p_dl": xml_text("DisplayList", '<LoadVertices Path="x/v" Count="1"/>',
                                       '<Matrix Path="x/m" Param="G_MTX_PROJECTION"/>'),
                "x/v": xml_vtx(VERTEX_TUPLES), "x/m": make_matrix(translate(1.0, 0.0, 0.0))}, "projection matrix")
        refuse({"x/s_dl": xml_text("DisplayList", '<LoadVertices Path="x/v" Count="1"/>',
                                       '<CallDisplayList Path=">0x05000000"/>'),
                "x/v": xml_vtx(VERTEX_TUPLES)}, "segmented address")
        refuse({"x/t_dl": xml_text("DisplayList", '<LoadVertices Path="x/v" Count="1"/>',
                                       '<SetTextureImage Path="x/nothere" Format="G_IM_FMT_RGBA" '
                                       'Size="G_IM_SIZ_16b" Width="8"/>'),
                "x/v": xml_vtx(VERTEX_TUPLES)}, "names a texture that is in neither")
        refuse({"x/ver_dl": xml_text("DisplayList", '<LoadVertices Path="x/v" Count="1"/>', version="1"),
                "x/v": xml_vtx(VERTEX_TUPLES)}, "the game reads version 0")
        refuse({"x/bad_dl": xml_text("DisplayList", '<LoadVertices Path="x/v" Count="1"/>'),
                "x/v": xml_text("DisplayList", '<LoadVertices Path="x/nothere" Count="1"/>')},
               "is not a vertex list", "--model-dl", "x/bad_dl")
        xml_lost = folder / "xml-lost.o2r"
        write_zip(xml_lost, {"x/l_dl": xml_text("DisplayList", '<LoadVertices Path="x/v" Count="1"/>',
                                                   '<SetTextureImage Path="x/nothere" Format="G_IM_FMT_RGBA" '
                                                   'Size="G_IM_SIZ_16b" Width="8"/>'),
                             "x/v": xml_vtx(VERTEX_TUPLES)})
        result = run("--model", str(xml_lost), "--info", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0 and not out.exists() and "texture x/nothere: MISSING" in result.stdout,
              f"xml missing texture --info: {result.returncode} {result.stdout} {result.stderr}")
        try:
            ship_swap.moved_vertices(xml_vtx([(0, 0, 0, 0, 0, 0, 0, 0, 0, 300)]), 1.0, (0.0, 0.0, 0.0), "v")
            check(False, "an XML vertex colour past 255 was accepted")
        except ship_swap.SwapError as error:
            check("out of range" in str(error), f"xml vertex range message: {error}")

        empty = folder / "empty.o2r"
        write_zip(empty, {"myship/ship_dl": make_dl("myship/ship_dl")})
        result = run("--model", str(empty), "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 2 and "draws no vertices" in result.stderr, f"empty model: {result.stderr}")
        lost = folder / "lost.o2r"
        write_zip(lost, {"myship/ship_dl": make_dl("myship/ship_dl", cmd_vtx("myship/ship_vtx", 3), cmd_tex("myship/nothere")),
                         "myship/ship_vtx": model_entries["myship/ship_vtx"]})
        result = run("--model", str(lost), "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 2 and "texture" in result.stderr and "neither the model nor sf64.o2r" in result.stderr,
              f"missing texture: {result.stderr}")
        paths = folder / "paths.o2r"
        write_zip(paths, {"myship/ship_dl": make_dl("myship/ship_dl", cmd_vtx("myship/ship_vtx", 3), cmd_raw(0x27)),
                          "myship/ship_vtx": model_entries["myship/ship_vtx"]})
        result = run("--model", str(paths), "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 2 and "by file path" in result.stderr, f"file path op: {result.stderr}")
        notmodel = folder / "plain.bin"
        notmodel.write_bytes(b"not a zip")
        result = run("--model", str(notmodel), "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 2 and "not a model in the mod format" in result.stderr, f"plain file: {result.stderr}")
        result = run("--model", str(folder / "nope"), "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 2 and "no file or folder at" in result.stderr, f"missing model: {result.stderr}")
        empty_folder = folder / "empty-folder"
        empty_folder.mkdir()
        result = run("--model", str(empty_folder), "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 2 and "is empty" in result.stderr, f"empty folder: {result.stderr}")
        for args, why in ((("--ship", "katt", "--model", str(model)), "both ship and model"),
                          (("--model", str(model), "--scale", "0"), "scale 0"),
                          (("--model", str(model), "--scale", "9"), "scale 9"),
                          (("--model", str(model), "--offset", "1,2"), "short offset"),
                          (("--model", str(model), "--offset", "a,b,c"), "bad offset"),
                          (("--ship", "katt", "--scale", "2"), "scale with a built-in ship"),
                          (("--ship", "katt", "--auto-fit"), "auto-fit with a built-in ship"),
                          (("--model", str(model), "--auto-fit", "--scale", "0.5"), "auto-fit with scale"),
                          (("--model", str(model), "--auto-fit", "--offset", "0,0,0"), "auto-fit with offset"),
                          (("--list", "--info"), "info with list"),
                          (("--info",), "info alone"),
                          (("--preview", str(folder / "x.png")), "preview alone"),
                          (("--list", "--preview", str(folder / "x.png")), "preview with list")):
            result = run(*args, "--o2r", str(archive), "--out", str(out))
            check(result.returncode == 2 and "error:" in result.stderr, f"{why}: {result.returncode} {result.stderr}")
        check(not out.exists(), "a refused model run left an archive")

        # ---- --auto-fit and --info ----
        check(ship_swap.auto_fit_placement(((-100.0, -10.0, 0.0), (50.0, 10.0, 100.0))) == (0.64, (16.0, 5.0, -27.5)),
              f"auto_fit_placement centred: {ship_swap.auto_fit_placement(((-100.0, -10.0, 0.0), (50.0, 10.0, 100.0)))}")
        check(ship_swap.auto_fit_placement(((-100.0, 0.0, -50.0), (100.0, 0.0, 50.0))) == (0.48, (0.0, 5.0, 4.5)),
              "auto_fit_placement by width")
        check(ship_swap.auto_fit_placement(((-5.0, 0.0, 0.0), (5.0, 0.0, 133.0))) == (1.0, (0.0, 5.0, -62.0)),
              f"auto_fit_placement by length: {ship_swap.auto_fit_placement(((-5.0, 0.0, 0.0), (5.0, 0.0, 133.0)))}")
        try:
            ship_swap.auto_fit_placement(((0.0, 0.0, 0.0), (0.0, 5.0, 10.0)))
            check(False, "a flat model was auto-fitted")
        except ship_swap.SwapError as error:
            check("is flat" in str(error), f"flat model message: {error}")

        wide = folder / "wide.o2r"
        wide_points = [(-100, 0, -50, 0, 0, 0, 0, 0, 0, 255), (100, 0, 50, 0, 0, 0, 0, 0, 0, 255)]
        write_zip(wide, {"wide/ship_dl": make_dl("wide/ship_dl", cmd_vtx("wide/ship_vtx", 2)), "wide/ship_vtx": make_vtx(wide_points)})
        result = run("--model", str(wide), "--auto-fit", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0, result.stderr)
        check("scale 0.48, offset (0.0, 5.0, 4.5), fitted to the Arwing body" in result.stdout, f"auto-fit output: {result.stdout}")
        with zipfile.ZipFile(out) as built:
            moved = built.read("ast_arwing/shipswap_wide_ship_vtx")
        for i, (x, y, z) in enumerate(((-100, 0, -50), (100, 0, 50))):
            want = (round((z * 0.48 + 4.5) + 62.0), round(x * 0.48 + 0.0), round(y * 0.48 + 5.0))
            got = struct.unpack_from("<hhh", moved, 0x44 + 16 * i)
            check(got == want, f"auto-fit vertex {i}: {got} != {want}")
        out.unlink()
        flat = folder / "flat.o2r"
        write_zip(flat, {"flat/ship_dl": make_dl("flat/ship_dl", cmd_vtx("flat/ship_vtx", 2)),
                         "flat/ship_vtx": make_vtx([(0, 0, 0, 0, 0, 0, 0, 0, 0, 255), (0, 5, 10, 0, 0, 0, 0, 0, 0, 255)])})
        result = run("--model", str(flat), "--auto-fit", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 2 and "is flat" in result.stderr, f"flat auto-fit: {result.stderr}")

        result = run("--model", str(wide), "--auto-fit", "--info", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0 and not out.exists(), f"auto-fit --info: {result.returncode} {result.stderr}")
        check("(auto-fit)" in result.stdout and "placement: scale 0.48, offset (0.0, 5.0, 4.5)" in result.stdout,
              f"auto-fit --info output: {result.stdout}")

        result = run("--model", str(model), "--info", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0 and not out.exists(), f"model --info: {result.returncode} {result.stderr}")
        for fragment in ("would write 8 entries", "nothing written", "display lists: 1",
                         "vertex lists copied and moved: 1 (3 vertices)",
                         "model box (x right, y up, z forward): x -84.0..100.0, y -60.0..41.0, z -50.0..62.0",
                         "placement: scale 1, offset (0.0, 0.0, 0.0)", "texture myship/ship_tex: copied from the model",
                         "light set myship/ship_lights: copied from the model", "limbs hidden: 2"):
            check(fragment in result.stdout, f"model --info misses '{fragment}': {result.stdout}")
        result = run("--model", str(lost), "--info", "--o2r", str(archive), "--out", str(out))
        lost_hash = ship_swap.crc64("myship/nothere")
        check(result.returncode == 0 and not out.exists() and f"texture (hash {lost_hash:016x}): MISSING" in result.stdout,
              f"missing texture --info: {result.returncode} {result.stdout} {result.stderr}")
        refs_model = folder / "refs.o2r"
        write_zip(refs_model, {"myship/ship_dl": make_dl("myship/ship_dl", cmd_vtx("myship/ship_vtx", 3), cmd_tex(WING)),
                               "myship/ship_vtx": model_entries["myship/ship_vtx"]})
        result = run("--model", str(refs_model), "--info", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0 and f"texture {WING}: in sf64.o2r" in result.stdout, f"sf64.o2r texture --info: {result.stdout}")
        result = run("--ship", "katt", "--info", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0 and not out.exists(), f"ship --info: {result.returncode} {result.stderr}")
        check("Katt's ship in place of the Arwing" in result.stdout and "would write 5 entries" in result.stdout
              and "placement: scale 0.95, offset (0.0, 3.0, 6.0)" in result.stdout
              and f"texture {WOLF}: in sf64.o2r" in result.stdout, f"ship --info output: {result.stdout}")
        result = run("--ship", "katt", "--info", "--o2r", str(folder / "nope.o2r"), "--out", str(out))
        check(result.returncode == 2 and "no file at" in result.stderr, f"ship --info no archive: {result.stderr}")
        default_folder = folder / "defaults"
        default_folder.mkdir()
        default_archive = default_folder / "fake.o2r"
        default_archive.write_bytes(archive.read_bytes())
        result = run("--ship", "katt", "--info", "--o2r", str(default_archive))
        check(result.returncode == 0 and str(default_folder / "mods" / "ship-swap.o2r") in result.stdout,
              f"ship --info default out: {result.stdout}")
        check(not (default_folder / "mods").exists(), "ship --info created the mods folder")

        # ---- triangles and the preview picture ----
        w0_vtx = (0x32 << 24) | (3 << 12) | (3 << 1)
        parsed = ship_swap.parse_display_list(
            make_dl("t/parse_dl", cmd_vtx("t/ship_vtx", 3), cmd_tri1(0, 1, 2), cmd_tri2(0, 1, 2, 2, 1, 0)), "t/parse_dl")
        check(parsed["vertices"] == [(0x60, ship_swap.crc64("t/ship_vtx"), w0_vtx)], f"parsed vertices {parsed['vertices']}")
        check(parsed["triangles"] == [(0x68, 0, 1, 2), (0x70, 0, 1, 2), (0x70, 2, 1, 0)], f"parsed triangles {parsed['triangles']}")

        tri_entries = {
            "t/ship_dl": make_dl("t/ship_dl", cmd_mtx("t/up", 0x06), cmd_vtx("t/ship_vtx", 3), cmd_tri1(0, 1, 2)),
            "t/up": make_matrix(translate(0.0, 0.0, 10.0)),
            "t/ship_vtx": make_vtx(VERTEX_TUPLES),
        }
        tri_model = folder / "tri.o2r"
        write_zip(tri_model, tri_entries)
        with zipfile.ZipFile(archive) as z:
            report = ship_swap.compile_swap(z, tri_entries, "t/ship_dl", 1.0, (0.0, 0.0, 0.0))
        check(len(report["triangles"]) == 1, f"triangle count {len(report['triangles'])}")
        check(report["triangles"][0] == ((100.0, -60.0, -40.0), (-84.0, 41.0, 72.0), (7.0, -3.0, 21.0)),
              f"placed triangle {report['triangles'][0]}")
        check(report["points"][0] == (100.0, -60.0, -40.0) and len(report["points"]) == 3, f"placed points {report['points']}")
        with zipfile.ZipFile(archive) as z:
            report = ship_swap.compile_swap(z, {"t/ship_dl": make_dl("t/ship_dl", cmd_tri1(0, 1, 2), cmd_vtx("t/ship_vtx", 3)),
                                                "t/ship_vtx": make_vtx(VERTEX_TUPLES)}, "t/ship_dl", 1.0, (0.0, 0.0, 0.0))
        check(report["triangles"] == [], "a triangle before its vertex load was drawn")
        with zipfile.ZipFile(archive) as z:
            report = ship_swap.compile_swap(z, {"t/ship_dl": make_dl("t/ship_dl", cmd_vtx("t/ship_vtx", 3), cmd_tri1(0, 1, 2)),
                                                "t/ship_vtx": make_vtx(VERTEX_TUPLES[:2])}, "t/ship_dl", 1.0, (0.0, 0.0, 0.0))
        check(report["triangles"] == [], "a triangle past the vertex list was drawn")

        prev = folder / "pics" / "tri.png"
        result = run("--model", str(tri_model), "--preview", str(prev), "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0 and out.is_file() and prev.is_file(), f"tri preview: {result.returncode} {result.stderr}")
        check(f"preview (side and top): {prev}" in result.stdout, f"preview line: {result.stdout}")
        width, height, rows = read_png(prev)
        check((width, height) == (2 * ship_swap.PREVIEW_MARGIN + 2 * ship_swap.PREVIEW_PANEL_W + ship_swap.PREVIEW_GAP,
                                  2 * ship_swap.PREVIEW_MARGIN + ship_swap.PREVIEW_LABEL + ship_swap.PREVIEW_PANEL_H),
              f"preview size {width}x{height}")
        flat = [px for row in rows for px in row]
        check(flat.count(ship_swap.PNG_MODEL) > 100, f"model pixels {flat.count(ship_swap.PNG_MODEL)}")
        check(flat.count(ship_swap.PNG_BOX) > 100, f"box pixels {flat.count(ship_swap.PNG_BOX)}")
        check(ship_swap.PNG_PANEL in flat and ship_swap.PNG_BACKGROUND in flat and ship_swap.PNG_TEXT in flat,
              "preview misses the panel, background or label colour")
        out.unlink()
        prev.unlink()

        prev = folder / "pics" / "dots.png"
        result = run("--model", str(model), "--preview", str(prev), "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0 and out.is_file() and prev.is_file(), f"dots preview: {result.stderr}")
        width, height, rows = read_png(prev)
        flat = [px for row in rows for px in row]
        check(flat.count(ship_swap.PNG_MODEL) >= 16 and flat.count(ship_swap.PNG_BOX) > 100,
              f"dots preview pixels {flat.count(ship_swap.PNG_MODEL)}")
        out.unlink()
        prev.unlink()

        prev = folder / "pics" / "katt.png"
        result = run("--ship", "katt", "--preview", str(prev), "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0 and out.is_file() and prev.is_file(), f"ship preview: {result.stderr}")
        width, height, rows = read_png(prev)
        flat = [px for row in rows for px in row]
        check(flat.count(ship_swap.PNG_MODEL) >= 18 and flat.count(ship_swap.PNG_BOX) > 100,
              f"ship preview pixels {flat.count(ship_swap.PNG_MODEL)}")
        out.unlink()
        prev.unlink()

        prev = folder / "pics" / "info.png"
        result = run("--model", str(tri_model), "--info", "--preview", str(prev), "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0 and not out.exists() and prev.is_file(), f"info preview: {result.stderr}")
        check("would write" in result.stdout and "nothing written now" in result.stdout, "info preview output")
        read_png(prev)
        prev.unlink()

        # ---- slots: wingmen (Bill and Katt), the Landmaster, the Blue Marine ----
        slots_archive = folder / "slots.o2r"
        slot_entries = make_slot_archive(slots_archive)
        result = run("--model", str(model), "--slot", "wingmen", "--o2r", str(slots_archive), "--out", str(out))
        check(result.returncode == 0, f"wingmen slot: {result.stderr}")
        check("in place of the wingmen's ships (Bill and Katt)" in result.stdout
              and f"{BILL}, {KATT}," in result.stdout and "limbs hidden" not in result.stdout, f"wingmen output: {result.stdout}")
        wing_vtx = "ast_allies/shipswap_myship_ship_vtx"
        with zipfile.ZipFile(out) as built:
            names = set(built.namelist())
            expected = {BILL, KATT, wing_vtx, "myship/ship_tex", "myship/ship_tex2", "myship/ship_lights"}
            check(names == expected, f"wingmen entries {sorted(names)}")
            bill, katt, moved_data = built.read(BILL), built.read(KATT), built.read(wing_vtx)
        check(len(bill) == len(model_entries["myship/ship_dl"]), f"wingmen body length {len(bill)}")
        for name, data in ((BILL, bill), (KATT, katt)):
            own = ship_swap.crc64(name)
            check(struct.unpack_from("<II", data, 0x50) == (own >> 32, own & 0xFFFFFFFF), f"{name} marker")
        check(bill[:0x50] == katt[:0x50] and bill[0x58:] == katt[0x58:], "the two wingmen bodies differ outside the marker")
        h = ship_swap.crc64(wing_vtx)
        check(struct.unpack_from("<II", bill, 0x60) == (h >> 32, h & 0xFFFFFFFF) and
              struct.unpack_from("<II", katt, 0x60) == (h >> 32, h & 0xFFFFFFFF), "wingmen vertex hash")
        for i, (x, y, z, flag, tc0, tc1, r, g, b, a) in enumerate(VERTEX_TUPLES):
            got = struct.unpack_from("<hhhHhhBBBB", moved_data, 0x44 + 16 * i)
            check(got == (x, y, z, flag, tc0, tc1, r, g, b, a), f"wingmen vertex {i} without pose: {got}")
        out.unlink()
        model_box = ((-84.0, -60.0, -50.0), (100.0, 41.0, 62.0))
        want_scale, want_offset = ship_swap.auto_fit_placement(model_box, ((-84.0, -39.0, -80.0), (84.0, 39.0, 77.0)),
                                                                (0.0, 0.0, -1.5))
        result = run("--model", str(model), "--slot", "wingmen", "--auto-fit", "--o2r", str(slots_archive), "--out", str(out))
        check(result.returncode == 0 and "fitted to the wingmen's ships" in result.stdout
              and f"scale {want_scale:g}, offset {want_offset}" in result.stdout, f"wingmen auto-fit: {result.stdout} {result.stderr}")
        with zipfile.ZipFile(out) as built:
            moved_data = built.read(wing_vtx)
        for i, (x, y, z, flag, tc0, tc1, r, g, b, a) in enumerate(VERTEX_TUPLES):
            want = (round(x * want_scale + want_offset[0]), round(y * want_scale + want_offset[1]),
                    round(z * want_scale + want_offset[2]))
            got = struct.unpack_from("<hhhHhhBBBB", moved_data, 0x44 + 16 * i)
            check(got == want + (flag, tc0, tc1, r, g, b, a), f"wingmen auto-fit vertex {i}: {got}")
        out.unlink()

        result = run("--model", str(model), "--slot", "landmaster", "--o2r", str(slots_archive), "--out", str(out))
        check(result.returncode == 0, f"landmaster slot: {result.stderr}")
        check("in place of the Landmaster" in result.stdout and f"{LANDMASTER}," in result.stdout, f"landmaster output: {result.stdout}")
        lm_vtx = "ast_landmaster/shipswap_myship_ship_vtx"
        with zipfile.ZipFile(out) as built:
            names = set(built.namelist())
            expected = {LANDMASTER, LANDMASTER_CANON, lm_vtx, "myship/ship_tex", "myship/ship_tex2", "myship/ship_lights"}
            check(names == expected, f"landmaster entries {sorted(names)}")
            body, canon, moved_data = built.read(LANDMASTER), built.read(LANDMASTER_CANON), built.read(lm_vtx)
            for name in ("myship/ship_tex", "myship/ship_tex2", "myship/ship_lights"):
                check(built.read(name) == model_entries[name], f"landmaster {name} changed")
        check(len(body) == len(model_entries["myship/ship_dl"]), "landmaster body length")
        own = ship_swap.crc64(LANDMASTER)
        check(struct.unpack_from("<II", body, 0x50) == (own >> 32, own & 0xFFFFFFFF), "landmaster body marker")
        canon_parsed = ship_swap.parse_display_list(canon, LANDMASTER_CANON)
        check(canon_parsed["vertices"] == [] and canon_parsed["refs"] == [] and canon_parsed["triangles"] == []
              and canon_parsed["end"] == (0xB8000000, 0) and len(canon) == 0x48 + 16 + 8,
              f"the Landmaster cannon was not emptied: {len(canon)}")
        own = ship_swap.crc64(LANDMASTER_CANON)
        check(struct.unpack_from("<II", canon, 0x50) == (own >> 32, own & 0xFFFFFFFF), "cannon marker")
        for i, (x, y, z, flag, tc0, tc1, r, g, b, a) in enumerate(VERTEX_TUPLES):
            got = struct.unpack_from("<hhhHhhBBBB", moved_data, 0x44 + 16 * i)
            check(got == (x, y, z, flag, tc0, tc1, r, g, b, a), f"landmaster vertex {i} without pose: {got}")
        out.unlink()
        want_scale, want_offset = ship_swap.auto_fit_placement(model_box, ((-52.0, 0.0, -65.0), (52.0, 58.0, 66.0)),
                                                                (0.0, 29.0, 0.5))
        result = run("--model", str(model), "--slot", "landmaster", "--auto-fit", "--o2r", str(slots_archive), "--out", str(out))
        check(result.returncode == 0 and "fitted to the Landmaster" in result.stdout
              and f"scale {want_scale:g}, offset {want_offset}" in result.stdout, f"landmaster auto-fit: {result.stdout} {result.stderr}")
        with zipfile.ZipFile(out) as built:
            moved_data = built.read(lm_vtx)
        for i, (x, y, z, flag, tc0, tc1, r, g, b, a) in enumerate(VERTEX_TUPLES):
            want = (round(x * want_scale + want_offset[0]), round(y * want_scale + want_offset[1]),
                    round(z * want_scale + want_offset[2]))
            got = struct.unpack_from("<hhhHhhBBBB", moved_data, 0x44 + 16 * i)
            check(got == want + (flag, tc0, tc1, r, g, b, a), f"landmaster auto-fit vertex {i}: {got}")
        out.unlink()

        result = run("--model", str(model), "--slot", "bluemarine", "--o2r", str(slots_archive), "--out", str(out))
        check(result.returncode == 0, f"blue marine slot: {result.stderr}")
        check("in place of the Blue Marine" in result.stdout and f"{BM_BODY}," in result.stdout, f"blue marine output: {result.stdout}")
        bm_vtx = "ast_blue_marine/shipswap_myship_ship_vtx"
        with zipfile.ZipFile(out) as built:
            names = set(built.namelist())
            expected = {BM_BODY, *BM_EMPTY, bm_vtx, "myship/ship_tex", "myship/ship_tex2", "myship/ship_lights"}
            check(names == expected, f"blue marine entries {sorted(names)}")
            body = built.read(BM_BODY)
            check(len(body) == len(model_entries["myship/ship_dl"]), "blue marine body length")
            own = ship_swap.crc64(BM_BODY)
            check(struct.unpack_from("<II", body, 0x50) == (own >> 32, own & 0xFFFFFFFF), "blue marine body marker")
            for name in BM_EMPTY:
                empty = built.read(name)
                parsed = ship_swap.parse_display_list(empty, name)
                check(parsed["vertices"] == [] and parsed["refs"] == [] and parsed["triangles"] == []
                      and parsed["end"] == (0xB8000000, 0) and len(empty) == 0x48 + 16 + 8, f"{name} was not emptied")
                own = ship_swap.crc64(name)
                check(struct.unpack_from("<II", empty, 0x50) == (own >> 32, own & 0xFFFFFFFF), f"{name} marker")
        out.unlink()
        result = run("--model", str(model), "--slot", "bluemarine", "--auto-fit", "--o2r", str(slots_archive), "--out", str(out))
        check(result.returncode == 0 and "fitted to the Blue Marine" in result.stdout,
              f"blue marine auto-fit: {result.stderr} {result.stdout}")
        out.unlink()
        for slot, count in (("wingmen", 6), ("landmaster", 6), ("bluemarine", 9)):
            result = run("--model", str(model), "--slot", slot, "--info", "--o2r", str(slots_archive), "--out", str(out))
            check(result.returncode == 0 and not out.exists() and "limbs hidden: none" in result.stdout
                  and f"would write {count} entries" in result.stdout,
                  f"{slot} --info: {result.returncode} {result.stdout} {result.stderr}")
        result = run("--ship", "starwolf", "--slot", "landmaster", "--o2r", str(slots_archive), "--out", str(out))
        check(result.returncode == 2 and "--ship is for the Arwing slot" in result.stderr, f"--ship with slot: {result.stderr}")
        result = run("--model", str(model), "--slot", "nope", "--o2r", str(slots_archive), "--out", str(out))
        check(result.returncode == 2, "--slot nope accepted")
        result = run("--model", str(model), "--slot", "landmaster", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 2 and "is not in this sf64.o2r" in result.stderr, f"slot target missing: {result.stderr}")
        check(not out.exists(), "a refused slot run left an archive")

        # ---- slots: enemy ships and the bosses drawn from one display list ----
        listed = run("--list", "--o2r", str(slots_archive))
        check(listed.returncode == 0, listed.stderr)
        check("slots (--slot):" in listed.stdout, f"--list misses the slot list: {listed.stdout}")
        for slot, (body, empties) in ENEMY_SLOTS.items():
            spec = ship_swap.SLOTS[slot]
            check(f"{slot:18} " in listed.stdout and f"from {body}" in listed.stdout, f"--list misses {slot}")
            result = run("--model", str(model), "--slot", slot, "--o2r", str(slots_archive), "--out", str(out))
            check(result.returncode == 0, f"{slot} slot: {result.stderr}")
            check(f"in place of {spec['title']}" in result.stdout and f"-> {body}, " in result.stdout,
                  f"{slot} output: {result.stdout}")
            vtx_name = spec["prefix"] + "myship_ship_vtx"
            with zipfile.ZipFile(out) as built:
                names = set(built.namelist())
                expected = {body, *empties, vtx_name, "myship/ship_tex", "myship/ship_tex2", "myship/ship_lights"}
                check(names == expected, f"{slot} entries {sorted(names)}")
                body_data, moved_data = built.read(body), built.read(vtx_name)
                for name in empties:
                    empty = built.read(name)
                    parsed = ship_swap.parse_display_list(empty, name)
                    check(parsed["vertices"] == [] and parsed["refs"] == [] and parsed["triangles"] == []
                          and parsed["end"] == (0xB8000000, 0) and len(empty) == 0x48 + 16 + 8,
                          f"{slot} {name} was not emptied: {len(empty)}")
                    own = ship_swap.crc64(name)
                    check(struct.unpack_from("<II", empty, 0x50) == (own >> 32, own & 0xFFFFFFFF), f"{slot} {name} marker")
            check(len(body_data) == len(model_entries["myship/ship_dl"]), f"{slot} body length")
            own = ship_swap.crc64(body)
            check(struct.unpack_from("<II", body_data, 0x50) == (own >> 32, own & 0xFFFFFFFF), f"{slot} body marker")
            for i, (x, y, z, flag, tc0, tc1, r, g, b, a) in enumerate(VERTEX_TUPLES):
                got = struct.unpack_from("<hhhHhhBBBB", moved_data, 0x44 + 16 * i)
                check(got == (x, y, z, flag, tc0, tc1, r, g, b, a), f"{slot} vertex {i} without pose: {got}")
            out.unlink()
            want_scale, want_offset = ship_swap.auto_fit_placement(model_box, spec["box"], spec["center"])
            result = run("--model", str(model), "--slot", slot, "--auto-fit", "--o2r", str(slots_archive), "--out", str(out))
            check(result.returncode == 0 and f"fitted to {spec['fit']}" in result.stdout
                  and f"scale {want_scale:g}, offset {want_offset}" in result.stdout,
                  f"{slot} auto-fit: {result.stdout} {result.stderr}")
            with zipfile.ZipFile(out) as built:
                moved_data = built.read(vtx_name)
            for i, (x, y, z, flag, tc0, tc1, r, g, b, a) in enumerate(VERTEX_TUPLES):
                want = (round(x * want_scale + want_offset[0]), round(y * want_scale + want_offset[1]),
                        round(z * want_scale + want_offset[2]))
                got = struct.unpack_from("<hhhHhhBBBB", moved_data, 0x44 + 16 * i)
                check(got == want + (flag, tc0, tc1, r, g, b, a), f"{slot} auto-fit vertex {i}: {got}")
            out.unlink()
        for slot, count in (("venom-fighter", 5), ("boss-katina-base", 6), ("boss-fortuna-base", 6),
                            ("boss-bolse-base", 6), ("boss-crusher", 5), ("starwolf-upgraded", 5)):
            result = run("--model", str(model), "--slot", slot, "--info", "--o2r", str(slots_archive), "--out", str(out))
            check(result.returncode == 0 and not out.exists() and "limbs hidden: none" in result.stdout
                  and f"would write {count} entries" in result.stdout and ship_swap.SLOTS[slot]["title"] in result.stdout,
                  f"{slot} --info: {result.returncode} {result.stdout} {result.stderr}")
        result = run("--model", str(model), "--slot", "venom-fighter", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 2 and "aVenomFighter1DL is not in this sf64.o2r" in result.stderr,
              f"enemy slot target missing: {result.stderr}")
        result = run("--ship", "starwolf", "--slot", "starwolf", "--o2r", str(slots_archive), "--out", str(out))
        check(result.returncode == 2 and "--ship is for the Arwing slot" in result.stderr, f"--ship with enemy slot: {result.stderr}")
        check(not out.exists(), "a refused enemy slot run left an archive")

        # ---- PNG pictures and texture entries ----
        rows = [bytes((x * 31 + y * 17 + i * 7) & 255 for x in range(4) for i in range(4)) for y in range(5)]
        w, h, rgba = ship_swap.png_rgba(make_png(4, 5, rows, 6, filters=[0, 1, 2, 3, 4]), "f")
        check((w, h, rgba) == (4, 5, b"".join(rows)), "PNG RGBA with the five filter types")
        w, h, rgba = ship_swap.png_rgba(make_png(2, 1, [bytes([1, 2, 3, 4, 5, 6])], 2, filters=[1]), "rgb")
        check((w, h, rgba) == (2, 1, bytes([1, 2, 3, 255, 4, 5, 6, 255])), f"PNG RGB: {rgba}")
        w, h, rgba = ship_swap.png_rgba(make_png(3, 1, [bytes([7, 8, 9])], 0), "gray")
        check(rgba == bytes([7, 7, 7, 255, 8, 8, 8, 255, 9, 9, 9, 255]), "PNG grey")
        w, h, rgba = ship_swap.png_rgba(make_png(2, 1, [bytes([7, 100, 8, 200])], 4, filters=[2]), "ga")
        check(rgba == bytes([7, 7, 7, 100, 8, 8, 8, 200]), "PNG grey and alpha")
        w, h, rgba = ship_swap.png_rgba(make_png(3, 1, [bytes([0, 1, 2])], 3, palette=bytes([255, 0, 0, 0, 255, 0, 0, 0, 255]),
                                                       trns=bytes([10, 200])), "pal")
        check(rgba == bytes([255, 0, 0, 10, 0, 255, 0, 200, 0, 0, 255, 255]), "PNG palette and tRNS")
        w, h, rgba = ship_swap.png_rgba(make_png(2, 1, [bytes([0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0,
                                                             0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08])], 6, depth=16), "16")
        check(rgba == bytes([0x12, 0x56, 0x9A, 0xDE, 0x01, 0x03, 0x05, 0x07]), f"PNG 16-bit: {rgba.hex()}")
        w, h, rgba = ship_swap.png_rgba(make_png(2, 1, [bytes([0xAB, 0xCD, 0x12, 0x34])], 0, depth=16), "g16")
        check(rgba == bytes([0xAB, 0xAB, 0xAB, 255, 0x12, 0x12, 0x12, 255]), "PNG 16-bit grey")

        def png_refuses(data, fragment):
            try:
                ship_swap.png_rgba(data, "x")
                check(False, f"a PNG was accepted ({fragment})")
            except ship_swap.SwapError as error:
                check(fragment in str(error), f"PNG error '{error}' misses '{fragment}'")

        png_refuses(b"\xff\xd8\xff\xe0" + b"\0" * 8, "is not a PNG picture")
        png_refuses(b"\x89PNG\r\n\x1a\n" + png_chunk(b"IEND", b""), "has no PNG header")
        png_refuses(make_png(1, 1, [bytes([1, 0, 0, 255])], 6, interlace=1), "only non-interlaced")
        png_refuses(make_png(1, 1, [bytes([1, 0, 0, 255])], 6, filters=[7]), "PNG filter 7 is not known")
        png_refuses(make_png(1, 1, [bytes([0])], 3), "has no PLTE chunk")
        png_refuses(make_png(1, 1, [bytes([0])], 0, depth=4), "is not read")
        for data, name, fragment in ((make_png(3, 4, [bytes(12)] * 4), "odd.png", "3x4"),
                                     (make_png(2048, 1, [bytes(2048 * 4)]), "wide.png", "2048x1")):
            try:
                ship_swap.png_texture(data, name)
                check(False, f"a {fragment} texture was accepted")
            except ship_swap.SwapError as error:
                check("power-of-two sides" in str(error) and fragment in str(error), f"texture {fragment}: {error}")
        tex_rows = [bytes((x + y * 8) & 255 for x in range(32)) for y in range(4)]
        tw, th, payload = ship_swap.png_texture(make_png(8, 4, tex_rows), "t.png")
        check((tw, th) == (8, 4) and ship_swap.resource_type(payload) == ship_swap.OTEX_TYPE
              and struct.unpack_from("<I", payload, 0x40)[0] == 1, "8x4 texture resource")
        check(struct.unpack_from("<IIIIffI", payload, 0x40) == (1, 8, 4, ship_swap.TEX_FLAG_LOAD_AS_IMG, 1.0, 1.0, 128),
              "8x4 texture fields")
        check(payload[0x5C:] == b"".join(tex_rows), "8x4 texture pixels")

        def tile_word(fmt, siz, line, tile, mask_t, mask_s):
            return struct.pack("<II", (0xF5 << 24) | (fmt << 21) | (siz << 19) | (line << 9),
                               (tile << 24) | (mask_t << 14) | (mask_s << 4))

        setup = ship_swap.texture_setup("t/tex", 8, 4)
        want = hash_command(0x20, "t/tex", (3 << 19) | 7) + tile_word(0, 3, 0, 7, 2, 3) + struct.pack("<II", 0xE6 << 24, 0)
        want += struct.pack("<II", 0xF3 << 24, (7 << 24) | ((8 * 4 - 1) << 12) | 512)
        want += struct.pack("<II", 0xE7 << 24, 0) + tile_word(0, 3, (8 * 2 + 7) >> 3, 0, 2, 3)
        want += struct.pack("<II", 0xF2 << 24, (((8 - 1) << 2) << 12) | ((4 - 1) << 2))
        check(setup == want, f"texture_setup(8, 4): {setup.hex()} != {want.hex()}")
        big = ship_swap.texture_setup("t/tex", 1024, 1024)
        check(len(big) == 64 and struct.unpack_from("<I", big, 36)[0] == (7 << 24) | (4095 << 12) | 4,
              f"texture_setup(1024, 1024) load block: {struct.unpack_from('<I', big, 36)[0]:#x}")
        try:
            ship_swap.mesh_model("empty", [{"verts": [], "tris": [], "texture": None}])
            check(False, "an empty mesh was accepted")
        except ship_swap.SwapError as error:
            check("no triangles" in str(error), f"empty mesh: {error}")

        # ---- OBJ, glTF and GLB model files ----
        assets = folder / "assets"
        assets.mkdir()
        paint_rows = [bytes([255, 0, 0, 255, 0, 255, 0, 128, 0, 0, 255, 0, 255, 255, 255, 255]), bytes([0, 0, 0, 255] * 4)]
        (assets / "ship.png").write_bytes(make_png(4, 2, paint_rows))
        (assets / "ship.mtl").write_text("newmtl paint\nKd 1 0 0\nmap_Kd ship.png\n", encoding="utf-8")
        (assets / "ship.obj").write_text(
            "mtllib ship.mtl\no ship\n"
            "v -1 0 -2\nv 1 0 -2\nv 1 0 2\nv -1 0 2\nv 0 2 0\n"
            "vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\n"
            "usemtl paint\n"
            "f 1/1 2/2 3/3\nf 1/1 3/3 4/4\nf 1/1 2/2 5/3\nf 2/2 3/3 5/4\nf 3/3 4/4 5/1\nf 4/4 1/1 5/2\n",
            encoding="utf-8")
        result = run("--model", str(assets / "ship.obj"), "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0, f"obj model: {result.stderr}")
        check("your model shipswap_model/ship_dl" in result.stdout and "1 vertex list copied and moved" in result.stdout
              and "1 textures or light sets copied" in result.stdout, f"obj output: {result.stdout}")
        model_vtx = "ast_arwing/shipswap_shipswap_model_ship_v0_c0"
        with zipfile.ZipFile(out) as built:
            names = set(built.namelist())
            expected = {BODY, model_vtx, "shipswap_model/ship_tex_0", WING_LIMB, *ship_swap.BROKEN}
            check(names == expected, f"obj entries {sorted(names)}")
            body, moved_data, tex = built.read(BODY), built.read(model_vtx), built.read("shipswap_model/ship_tex_0")
        check(len(body) == 224, f"obj body length {len(body)}")
        parsed = ship_swap.parse_display_list(body, BODY)
        check(len(parsed["refs"]) == 1 and parsed["refs"][0][1] == ship_swap.crc64("shipswap_model/ship_tex_0")
              and parsed["refs"][0][2] == 0x20, f"obj texture ref {parsed['refs']}")
        check(len(parsed["vertices"]) == 1 and (struct.unpack_from("<I", body, parsed["vertices"][0][0] - 8)[0] >> 12) & 0xFF == 8,
              f"obj vertex command {parsed['vertices']}")
        check(len(parsed["triangles"]) == 6 and parsed["end"] == (0xB8000000, 0), f"obj triangles {len(parsed['triangles'])}")
        check(struct.unpack_from("<I", moved_data, 0x40)[0] == 8, f"obj vertex count {struct.unpack_from('<I', moved_data, 0x40)[0]}")
        got = struct.unpack_from("<hhhHhhBBBB", moved_data, 0x44)
        check(got == (12, -25, 0, 0, 0, 64, 255, 0, 0, 255), f"obj first vertex {got}")
        check(ship_swap.resource_type(tex) == ship_swap.OTEX_TYPE and struct.unpack_from("<I", tex, 0x40)[0] == 1,
              "obj texture is not an OTEX version 1")
        check(struct.unpack_from("<IIIIffI", tex, 0x40) == (1, 4, 2, ship_swap.TEX_FLAG_LOAD_AS_IMG, 1.0, 1.0, 32),
              f"obj texture header {struct.unpack_from('<IIIIffI', tex, 0x40)}")
        check(tex[0x5C:] == b"".join(paint_rows), "obj texture pixels")
        out.unlink()
        result = run("--model", str(assets / "ship.obj"), "--auto-fit", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0 and "scale 1.33, offset (0.0, -28.25, 4.5), fitted to the Arwing body" in result.stdout,
              f"obj auto-fit: {result.stdout} {result.stderr}")
        with zipfile.ZipFile(out) as built:
            moved_data = built.read(model_vtx)
        check(struct.unpack_from("<hhh", moved_data, 0x44) == (0, -33, -28),
              f"obj auto-fit first vertex {struct.unpack_from('<hhh', moved_data, 0x44)}")
        out.unlink()

        (assets / "nofaces.obj").write_text("v 0 0 0\nv 1 0 0\n", encoding="utf-8")
        (assets / "bad.obj").write_text("v 0 0 zero\n", encoding="utf-8")
        (assets / "ship.jpg").write_bytes(b"\xff\xd8\xff\xe0jpg")
        (assets / "jpeg.mtl").write_text("newmtl paint\nmap_Kd ship.jpg\n", encoding="utf-8")
        (assets / "jpeg.obj").write_text("mtllib jpeg.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl paint\nf 1 2 3\n", encoding="utf-8")
        (assets / "lost.mtl").write_text("newmtl paint\nmap_Kd nothere.png\n", encoding="utf-8")
        (assets / "lost.obj").write_text("mtllib lost.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl paint\nf 1 2 3\n", encoding="utf-8")
        (assets / "ship.fbx").write_bytes(b"fbx")
        for path, fragment in (("nofaces.obj", "has no faces"), ("bad.obj", "a vertex line is not numbers"),
                               ("jpeg.obj", "is not a PNG"), ("lost.obj", "is not next to the OBJ"),
                               ("ship.fbx", "an .obj, .gltf or .glb")):
            result = run("--model", str(assets / path), "--o2r", str(archive), "--out", str(out))
            check(result.returncode == 2 and fragment in result.stderr, f"{path}: {result.returncode} {result.stderr}")
        check(not out.exists(), "a refused model file run left an archive")

        gl_png = make_png(2, 2, [bytes([10, 20, 30, 255, 40, 50, 60, 128]), bytes([70, 80, 90, 255, 100, 110, 120, 0])])
        doc, binary = make_gltf_doc(gl_png)
        (assets / "ship_gl.png").write_bytes(gl_png)
        (assets / "ship.bin").write_bytes(binary)
        external = json.loads(json.dumps(doc))
        external["buffers"] = [{"uri": "ship.bin", "byteLength": len(binary)}]
        external["images"] = [{"uri": "ship_gl.png"}]
        (assets / "ship.gltf").write_text(json.dumps(external), encoding="utf-8")
        embedded = json.loads(json.dumps(doc))
        embedded["buffers"] = [{"byteLength": len(binary)}]
        (assets / "ship.glb").write_bytes(make_glb(embedded, binary))
        result = run("--model", str(assets / "ship.gltf"), "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0, f"gltf model: {result.stderr}")
        check("your model shipswap_model/ship_dl" in result.stdout and "1 textures or light sets copied" in result.stdout,
              f"gltf output: {result.stdout}")
        gltf_bytes = out.read_bytes()
        with zipfile.ZipFile(out) as built:
            names = set(built.namelist())
            expected = {BODY, model_vtx, "shipswap_model/ship_tex_0", WING_LIMB, *ship_swap.BROKEN}
            check(names == expected, f"gltf entries {sorted(names)}")
            body, moved_data, tex = built.read(BODY), built.read(model_vtx), built.read("shipswap_model/ship_tex_0")
        parsed = ship_swap.parse_display_list(body, BODY)
        check(len(parsed["triangles"]) == 4 and len(parsed["refs"]) == 1 and len(parsed["vertices"]) == 1,
              f"gltf body: {len(parsed['triangles'])} triangles, {len(parsed['refs'])} refs")
        check(struct.unpack_from("<I", moved_data, 0x40)[0] == 5, "gltf vertex count")
        got = struct.unpack_from("<hhhHhhBBBB", moved_data, 0x44)
        check(got == (62, 0, 0, 0, 0, 0, 255, 255, 255, 255), f"gltf first vertex {got}")
        got = struct.unpack_from("<hhhHhhBBBB", moved_data, 0x44 + 16 * 3)
        check(got == (162, 0, 0, 0, 64, 64, 255, 255, 255, 255), f"gltf vertex 3 {got}")
        check(tex[0x5C:] == b"".join([bytes([10, 20, 30, 255, 40, 50, 60, 128]), bytes([70, 80, 90, 255, 100, 110, 120, 0])]),
              "gltf texture pixels")
        out.unlink()
        result = run("--model", str(assets / "ship.glb"), "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0 and out.read_bytes() == gltf_bytes, f"glb model: {result.returncode} {result.stderr}")
        out.unlink()

        (assets / "broken.gltf").write_text("{not json", encoding="utf-8")
        (assets / "bad.glb").write_bytes(b"notgltf")
        jpg_doc = json.loads(json.dumps(external))
        jpg_doc["images"] = [{"uri": "ship.jpg"}]
        (assets / "jpeg.gltf").write_text(json.dumps(jpg_doc), encoding="utf-8")
        lost_doc = json.loads(json.dumps(external))
        lost_doc["buffers"] = [{"uri": "nothere.bin", "byteLength": len(binary)}]
        (assets / "lost.gltf").write_text(json.dumps(lost_doc), encoding="utf-8")
        for path, fragment in (("broken.gltf", "as glTF JSON"), ("jpeg.gltf", "is not a PNG"),
                               ("bad.glb", "is not a glTF binary file"), ("lost.gltf", "is not next to the model")):
            result = run("--model", str(assets / path), "--o2r", str(archive), "--out", str(out))
            check(result.returncode == 2 and fragment in result.stderr, f"{path}: {result.returncode} {result.stderr}")
        check(not out.exists(), "a refused glTF run left an archive")

        # ---- XML elements: LightColor, LoadTextureBlock, unknown elements, unused entries ----
        xml_new = folder / "xmlnew.o2r"
        write_zip(xml_new, {
            "xn/ship_dl": xml_text("DisplayList",
                '<LoadVertices Path="xn/vtx" Count="3" VertexBufferIndex="0"/>',
                '<Triangle1 V00="0" V01="1" V02="2"/>',
                '<SetTextureImage Path="xn/tex" Format="G_IM_FMT_RGBA" Size="G_IM_SIZ_16b" Width="8"/>',
                '<LoadTextureBlock Path="xn/tex2" Format="G_IM_FMT_RGBA" Size="G_IM_SIZ_16b" Width="8" Height="8"/>',
                '<LightColor N="2" Col="0x00FFFFFF"/>',
                '<PipeSync/>',
                '<Bogus Thing="1"/>'),
            "xn/vtx": xml_vtx(VERTEX_TUPLES),
            "xn/tex": b"TEXTURE-A",
            "xn/tex2": b"TEXTURE-B",
            "xn/spare": b"SPARE",
        })
        result = run("--model", str(xml_new), "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0, f"xml new elements: {result.stderr}")
        check("note: xn/ship_dl: element <Bogus> is not one the game's XML reader knows (the game turns it into a pipe sync)"
              in result.stdout, f"xml unknown note: {result.stdout}")
        check("note: model entries not used: xn/spare" in result.stdout, f"xml unused note: {result.stdout}")
        xn_vtx = "ast_arwing/shipswap_xn_vtx"
        with zipfile.ZipFile(out) as built:
            names = set(built.namelist())
            check(names == {BODY, xn_vtx, "xn/tex", "xn/tex2", WING_LIMB, *ship_swap.BROKEN}, f"xml new entries {sorted(names)}")
            body = built.read(BODY)
        root = ship_swap.xml_root(body, BODY)
        tags = [child.tag for child in root]
        check(tags == ["LoadVertices", "Triangle1", "SetTextureImage", "LoadTextureBlock", "LightColor", "PipeSync", "Bogus",
                       "EndDisplayList"], f"xml new body tags {tags}")
        check([e.get("Path") for e in root.findall("SetTextureImage")] == ["xn/tex"]
              and [e.get("Path") for e in root.findall("LoadTextureBlock")] == ["xn/tex2"], "xml texture paths")
        check(root.find("LightColor").get("Col") == "0x00FFFFFF" and root.find("LightColor").get("N") == "2", "LightColor changed")
        out.unlink()
        result = run("--model", str(xml_new), "--info", "--o2r", str(archive), "--out", str(out))
        check(result.returncode == 0 and not out.exists() and "texture xn/tex2: copied from the model" in result.stdout
              and "note: model entries not used: xn/spare" in result.stdout, f"xml new --info: {result.stdout}")
        refuse({"xn/light0_dl": xml_text("DisplayList", '<LightColor N="0" Col="0x00FFFFFF"/>')}, "light numbers 1 to 8")
        refuse({"xn/light9_dl": xml_text("DisplayList", '<LightColor N="9" Col="0x00FFFFFF"/>')}, "light numbers 1 to 8")
        refuse({"xn/lightc_dl": xml_text("DisplayList", '<LightColor N="1" Col="white"/>')}, "without a number in Col")
        refuse({"xn/cull_dl": xml_text("DisplayList", '<CullDisplayList Count="1"/>')},
               "uses CullDisplayList; this tool does not copy it")

    print(f"ship_swap_test: OK ({checks} checks)")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except AssertionError as error:
        print(f"ship_swap_test: FAIL: {error}")
        sys.exit(1)
