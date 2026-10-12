"""Read-only FaceGen geometry tools, independent of the game's runtime.

EGM/TRI layouts follow https://facegen.com/dl/sdk/doc/manual/fileformats.html.
F2TR v4 follows locally validated ER assets; its extra records remain opaque.
No slider mapping, texture generation, normal rebuilding or engine upload is
implied. Source coordinates and vertex ordering are retained throughout.
"""

from dataclasses import dataclass
import math
import struct
from collections.abc import Mapping, Sequence


class FaceGenError(ValueError):
    """Malformed, unsupported or deliberately oversized geometry data."""


Vec3 = tuple[float, float, float]
_MAX_VERTICES = 1_000_000
_MAX_MODES = 4096
_MAX_MODE_VERTICES = 8_000_000
_MAX_FACETS = 2_000_000
_MAX_FILE_BYTES = 256 * 1024 * 1024


@dataclass(frozen=True)
class Egm:
    vertex_count: int
    symmetric_count: int
    asymmetric_count: int
    geometry_basis: int
    scales: tuple[float, ...]
    modes: tuple[tuple[Vec3, ...], ...]


@dataclass(frozen=True)
class Tri:
    vertices: tuple[Vec3, ...]
    triangles: tuple[tuple[int, int, int], ...]
    quads: tuple[tuple[int, int, int, int], ...]
    uvs: tuple[tuple[float, float], ...]
    triangle_uv_indices: tuple[tuple[int, int, int], ...]
    quad_uv_indices: tuple[tuple[int, int, int, int], ...]
    indexed_uvs: bool


@dataclass(frozen=True)
class MeshMap:
    tri_name: str
    indices: tuple[int, ...]


@dataclass(frozen=True)
class ExtraMap:
    """Observed xyz/uint32 records; their engine meaning is not established."""

    tri_name: str
    identifier: int
    records: tuple[tuple[float, float, float, int], ...]


@dataclass(frozen=True)
class F2tr:
    meshes: tuple[MeshMap, ...]
    extras: tuple[ExtraMap, ...]


def _header(data: bytes, magic: bytes, size: int) -> None:
    if len(data) < size or len(data) > _MAX_FILE_BYTES or data[:len(magic)] != magic:
        raise FaceGenError("Invalid magic, truncated header or oversized file")


def _finite(rows: Sequence[Sequence[float]], label: str) -> None:
    if not all(math.isfinite(c) for row in rows for c in row):
        raise FaceGenError(f"Nonfinite {label}")


def parse_egm(data: bytes) -> Egm:
    """Decode FREGM002 modes into scaled xyz deltas with exact size checks."""
    _header(data, b"FREGM002", 64)
    vertices, symmetric, asymmetric, basis = struct.unpack_from("<4I", data, 8)
    modes_count = symmetric + asymmetric
    if not 0 < vertices <= _MAX_VERTICES or modes_count > _MAX_MODES:
        raise FaceGenError("EGM count exceeds supported limits")
    if vertices * modes_count > _MAX_MODE_VERTICES:
        raise FaceGenError("EGM decoded size exceeds supported limit")
    if data[24:64] != bytes(40):
        raise FaceGenError("Unsupported EGM reserved fields")
    stride = 4 + vertices * 6
    if len(data) != 64 + modes_count * stride:
        raise FaceGenError("EGM counts do not match exact file length")
    scales, modes = [], []
    for index in range(modes_count):
        offset = 64 + index * stride
        scale = struct.unpack_from("<f", data, offset)[0]
        if not math.isfinite(scale):
            raise FaceGenError("Nonfinite EGM scale")
        # The format specifies a scale factor, without a required sign.
        delta = tuple(tuple(c * scale for c in xyz) for xyz in
                      struct.iter_unpack("<3h", data[offset + 4:offset + stride]))
        _finite(delta, "EGM delta")
        scales.append(scale)
        modes.append(delta)
    return Egm(vertices, symmetric, asymmetric, basis, tuple(scales), tuple(modes))


def parse_tri(data: bytes) -> Tri:
    """Decode FRTRI003 base topology; reject labels and embedded morphs.

    Both per-vertex and separately indexed UVs are supported. Named difference
    and statistical morph variants require a separate implementation.
    """
    _header(data, b"FRTRI003", 64)
    v, t, q, lv, ls, x, ext, md, ms, k = struct.unpack_from("<10i", data, 8)
    if min(v, t, q, lv, ls, x, ext, md, ms, k) < 0:
        raise FaceGenError("Negative TRI count or flags")
    if not 0 < v <= _MAX_VERTICES or t + q > _MAX_FACETS or x > _MAX_FACETS * 4:
        raise FaceGenError("TRI count exceeds supported limits")
    if lv or ls or md or ms or k:
        raise FaceGenError("TRI labels and named difference/stat morphs are unsupported")
    if ext & ~1 or (x and not ext & 1) or data[48:64] != bytes(16):
        raise FaceGenError("Unsupported TRI extension or reserved fields")
    uv_count = (x if x else v) if ext & 1 else 0
    indexed = bool(x and ext & 1)
    expected = 64 + v * 12 + t * 12 + q * 16 + uv_count * 8
    if indexed:
        expected += t * 12 + q * 16
    if len(data) != expected:
        raise FaceGenError("TRI counts do not match exact file length")
    offset = 64

    def take(fmt: str, count: int) -> tuple:
        nonlocal offset
        end = offset + struct.calcsize(fmt) * count
        rows = tuple(struct.iter_unpack(fmt, data[offset:end]))
        offset = end
        return rows

    vertices, triangles, quads = take("<3f", v), take("<3I", t), take("<4I", q)
    uvs = take("<2f", uv_count)
    uv_tri = take("<3I", t) if indexed else ()
    uv_quad = take("<4I", q) if indexed else ()
    _finite(vertices, "TRI vertex")
    _finite(uvs, "TRI UV")
    if any(i >= v for face in triangles + quads for i in face):
        raise FaceGenError("TRI facet index is outside the vertex array")
    if any(i >= uv_count for face in uv_tri + uv_quad for i in face):
        raise FaceGenError("TRI UV index is outside the texture coordinate array")
    return Tri(vertices, triangles, quads, uvs, uv_tri, uv_quad, indexed)


def evaluate(egm: Egm, base_vertices: Sequence[Vec3],
             symmetric: Sequence[float], asymmetric: Sequence[float]) -> tuple[Vec3, ...]:
    """Return base + sum(coefficient * mode), preserving source coordinates.

    Coefficients are explicit basis coordinates, not UI slider values. A zero
    vector returns the base positions without a numerical modification.
    """
    if len(base_vertices) != egm.vertex_count:
        raise FaceGenError("Base vertex count does not match EGM")
    if len(symmetric) != egm.symmetric_count or len(asymmetric) != egm.asymmetric_count:
        raise FaceGenError("Coefficient counts do not match EGM")
    if len(egm.modes) != egm.symmetric_count + egm.asymmetric_count:
        raise FaceGenError("EGM mode array does not match its declared counts")
    coefficients = tuple(symmetric) + tuple(asymmetric)
    if any(isinstance(c, bool) or not isinstance(c, (float, int)) for c in coefficients):
        raise FaceGenError("Coefficients must be finite numbers")
    try:
        if not all(math.isfinite(c) for c in coefficients):
            raise FaceGenError("Nonfinite coefficient")
        if any(len(v) != 3 for v in base_vertices):
            raise FaceGenError("Base vertices must have three components")
        _finite(base_vertices, "base vertex")
        active = [(c, mode) for c, mode in zip(coefficients, egm.modes) if c != 0]
        if any(len(mode) != egm.vertex_count or any(len(v) != 3 for v in mode)
               for _, mode in active):
            raise FaceGenError("EGM mode dimensions do not match base vertices")
        if not active:
            return tuple(tuple(v) for v in base_vertices)
        result = tuple(tuple(base[k] + math.fsum(c * mode[i][k] for c, mode in active)
                             for k in range(3)) for i, base in enumerate(base_vertices))
        _finite(result, "evaluated geometry")
        return result
    except FaceGenError:
        raise
    except (OverflowError, TypeError, ValueError) as exc:
        raise FaceGenError("Invalid or overflowing geometry evaluation") from exc


def evaluate_float32(egm: Egm, base_vertices: Sequence[Vec3],
                     symmetric: Sequence[float], asymmetric: Sequence[float]) -> tuple[Vec3, ...]:
    """Evaluate ordered float32 deltas, then add the base once.

    This separately implements the observed ER accumulation order, retaining
    ``evaluate`` as the higher-precision offline reference. Expanded EGM modes
    are rounded to float32 before multiplication. Runtime comparison must
    establish expansion/output parity; no normals or named morphs are applied.
    """
    if not 0 < egm.vertex_count <= _MAX_VERTICES or len(base_vertices) != egm.vertex_count:
        raise FaceGenError('Base vertex count does not match supported EGM')
    if len(symmetric) != egm.symmetric_count or len(asymmetric) != egm.asymmetric_count:
        raise FaceGenError('Coefficient counts do not match EGM')
    if (len(egm.modes) != egm.symmetric_count + egm.asymmetric_count
            or len(egm.modes) > _MAX_MODES
            or len(egm.modes) * egm.vertex_count > _MAX_MODE_VERTICES):
        raise FaceGenError('Unsupported EGM mode dimensions')

    def f32(value):
        if isinstance(value, bool) or not isinstance(value, (float, int)):
            raise FaceGenError('Geometry inputs must be finite numbers')
        try:
            result = struct.unpack('<f', struct.pack('<f', value))[0]
        except (OverflowError, struct.error) as exc:
            raise FaceGenError('Geometry value exceeds float32') from exc
        if not math.isfinite(result):
            raise FaceGenError('Nonfinite geometry value')
        return result

    if any(len(vertex) != 3 for vertex in base_vertices):
        raise FaceGenError('Base vertices must have three components')
    base = tuple(tuple(map(f32, vertex)) for vertex in base_vertices)
    coefficients = tuple(map(f32, tuple(symmetric) + tuple(asymmetric)))
    delta = [[0.0, 0.0, 0.0] for _ in base]
    for coefficient, mode in zip(coefficients, egm.modes):
        if len(mode) != egm.vertex_count or any(len(vertex) != 3 for vertex in mode):
            raise FaceGenError('EGM mode dimensions do not match base vertices')
        for index, vertex in enumerate(mode):
            expanded = tuple(map(f32, vertex))
            if coefficient != 0:
                for axis in range(3):
                    delta[index][axis] = f32(delta[index][axis] + f32(coefficient * expanded[axis]))
    return tuple(tuple(f32(point[axis] + change[axis]) for axis in range(3))
                 for point, change in zip(base, delta))


def parse_f2tr_v4(data: bytes, tri_vertex_counts: Mapping[str, int],
                  mesh_vertex_counts: Sequence[int] | None = None) -> F2tr:
    """Read the observed ER v4 mapping without modifying or rewriting it.

    Names resolve only against the supplied TRI inventory, never the filesystem.
    Optional mesh counts prove alignment with a separately parsed FLVER.
    """
    _header(data, b"F2TR\0\0", 24)
    version, zero, header_size, mesh_count, mesh_size, extra_count, extra_size = struct.unpack_from("<7H", data, 6)
    if (version, zero, header_size, mesh_size, extra_size) != (4, 0, 24, 40, 24):
        raise FaceGenError("Unsupported F2TR version or record sizes")
    if data[20:24] != bytes(4) or mesh_count + extra_count > 4096:
        raise FaceGenError("Invalid F2TR header")
    table_end = 24 + mesh_count * 40 + extra_count * 24
    if table_end > len(data):
        raise FaceGenError("Truncated F2TR record table")
    if mesh_vertex_counts is not None and len(mesh_vertex_counts) != mesh_count:
        raise FaceGenError("F2TR mesh count does not match FLVER")

    def span(offset: int, size: int, alignment: int = 2) -> None:
        if offset < table_end or offset % alignment or size > len(data) - offset:
            raise FaceGenError("F2TR payload is outside bounds or misaligned")

    names = {}

    def name_at(offset: int) -> str:
        if offset in names:
            return names[offset]
        span(offset, 2)
        end = offset
        while end + 2 <= len(data) and data[end:end + 2] != b"\0\0":
            end += 2
            if end - offset > 8192:
                raise FaceGenError("F2TR name exceeds supported length")
        if end + 2 > len(data):
            raise FaceGenError("Unterminated F2TR name")
        try:
            name = data[offset:end].decode("utf-16le")
        except UnicodeError as exc:
            raise FaceGenError("Invalid F2TR UTF-16 name") from exc
        count = tri_vertex_counts.get(name)
        if type(count) is not int or not 0 < count <= _MAX_VERTICES:
            raise FaceGenError("F2TR name has no valid TRI vertex inventory")
        names[offset] = name
        return name

    meshes, extras = [], []
    total_indices = 0
    for index in range(mesh_count):
        name_offset, indices_offset, zero_a, zero_b, count = struct.unpack_from("<5Q", data, 24 + index * 40)
        total_indices += count
        if zero_a or zero_b or count > _MAX_VERTICES or total_indices > _MAX_MODE_VERTICES:
            raise FaceGenError("Invalid F2TR mesh record")
        if mesh_vertex_counts is not None and count != mesh_vertex_counts[index]:
            raise FaceGenError("F2TR map count does not match FLVER vertices")
        span(indices_offset, count * 2)
        name = name_at(name_offset)
        indices = tuple(i[0] for i in struct.iter_unpack("<h", data[indices_offset:indices_offset + count * 2]))
        if any(not 0 <= i < tri_vertex_counts[name] for i in indices):
            raise FaceGenError("F2TR vertex index is outside TRI")
        meshes.append(MeshMap(name, indices))
    for index in range(extra_count):
        name_offset, records_offset, count, identifier, zero = struct.unpack_from("<QQHHI", data, 24 + mesh_count * 40 + index * 24)
        if zero:
            raise FaceGenError("Unsupported F2TR extra reserved field")
        span(records_offset, count * 16, 4)
        name = name_at(name_offset)
        records = tuple(struct.iter_unpack("<3fI", data[records_offset:records_offset + count * 16]))
        _finite([r[:3] for r in records], "F2TR extra record")
        extras.append(ExtraMap(name, identifier, records))
    return F2tr(tuple(meshes), tuple(extras))
