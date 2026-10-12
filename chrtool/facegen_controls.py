"""Original, read-only FRCTL001 control/distribution parser.

Layout: https://facegen.com/dl/sdk/doc/manual/fileformats.html (CTL section).
This preserves source axes and column order; it does not interpret game UI
sliders, apply controls, invert distributions or generate appearance data.
"""

from dataclasses import dataclass
import math
import struct

from .facegen import FaceGenError


# Source format identifiers, retained verbatim in their documented order.
RACE_GROUPS = ("All", "Afro", "Asia", "Eind", "Euro")
_MAX_BYTES = 64 * 1024 * 1024
_MAX_BASIS = 1024
_MAX_CONTROLS = 4096
_MAX_LABEL_BYTES = 65536
_MAX_FLOATS = 2_000_000


@dataclass(frozen=True)
class LinearControl:
    axis: tuple[float, ...]
    label_bytes: bytes

    @property
    def label(self) -> str:
        """Display only; original label bytes are preserved without decoding loss."""
        return self.label_bytes.decode("utf-8", errors="backslashreplace")


@dataclass(frozen=True)
class PairedOffsetControl:
    geometry_axis: tuple[float, ...]
    geometry_offset: float
    texture_axis: tuple[float, ...]
    texture_offset: float


@dataclass(frozen=True)
class RaceControls:
    race: str
    age: PairedOffsetControl
    gender: PairedOffsetControl


@dataclass(frozen=True)
class RaceMorphControl:
    source_race: str
    target_race: str
    geometry_axis: tuple[float, ...]
    texture_axis: tuple[float, ...]
    offset: float


@dataclass(frozen=True)
class CombinedDensity:
    mean: tuple[float, ...]
    weighted_basis_columns: tuple[tuple[float, ...], ...]


@dataclass(frozen=True)
class RaceDensity:
    race: str
    combined: CombinedDensity
    # Documentation describes these as square float arrays without explicitly
    # giving row/column order. Preserve flat wire order instead of guessing.
    geometry_density_values: tuple[float, ...]
    texture_density_values: tuple[float, ...]


@dataclass(frozen=True)
class Controls:
    geometry_basis: int
    texture_basis: int
    geometry_symmetric_size: int
    geometry_asymmetric_size: int
    texture_symmetric_size: int
    texture_asymmetric_size: int
    geometry_symmetric: tuple[LinearControl, ...]
    geometry_asymmetric: tuple[LinearControl, ...]
    texture_symmetric: tuple[LinearControl, ...]
    texture_asymmetric: tuple[LinearControl, ...]
    race_controls: tuple[RaceControls, ...]
    race_morph_controls: tuple[RaceMorphControl, ...]
    race_densities: tuple[RaceDensity, ...]
    male_all_races: CombinedDensity | None
    female_all_races: CombinedDensity | None


class _Reader:
    def __init__(self, data: bytes):
        self.data = data
        self.offset = 8
        self.float_count = 0

    def bytes(self, count: int) -> bytes:
        if count < 0 or count > len(self.data) - self.offset:
            raise FaceGenError(f"Truncated CTL at offset {self.offset}")
        start = self.offset
        self.offset += count
        return self.data[start:self.offset]

    def uint(self) -> int:
        return struct.unpack("<I", self.bytes(4))[0]

    def floats(self, count: int) -> tuple[float, ...]:
        self.float_count += count
        if count < 0 or self.float_count > _MAX_FLOATS:
            raise FaceGenError("CTL decoded float count exceeds supported limit")
        values = tuple(x[0] for x in struct.iter_unpack("<f", self.bytes(count * 4)))
        if not all(math.isfinite(x) for x in values):
            raise FaceGenError(f"Nonfinite CTL float ending at offset {self.offset}")
        return values


def parse_ctl(data: bytes) -> Controls:
    """Parse the documented older or optional two-distribution newer CTL form.

    Labels remain length-delimited bytes, including embedded zero/non-UTF8
    bytes. Counts and floats are bounded before allocation. Unrecognized
    versions, incomplete optional sections and trailing data are rejected.
    """
    if len(data) < 32 or len(data) > _MAX_BYTES or data[:8] != b"FRCTL001":
        raise FaceGenError("Unsupported CTL magic, truncated header or oversized file")
    reader = _Reader(data)
    geometry_basis, texture_basis = reader.uint(), reader.uint()
    gs, ga, ts, ta = (reader.uint() for _ in range(4))
    if max(gs, ga, ts, ta) > _MAX_BASIS:
        raise FaceGenError("CTL basis dimension exceeds supported limit")
    combined_size = gs + ts
    # The unconditional tail is fixed by dimensions, independently of labels.
    fixed_floats = 10 * (gs + 1 + ts + 1) + 20 * (gs + ts + 1)
    fixed_floats += 5 * (combined_size + combined_size ** 2 + gs ** 2 + ts ** 2)
    if fixed_floats > _MAX_FLOATS:
        raise FaceGenError("CTL density dimensions exceed supported limit")
    if 16 + fixed_floats * 4 > len(data) - reader.offset:
        raise FaceGenError("CTL dimensions exceed available file length")

    groups = []
    total_controls = 0
    for dimension in (gs, ga, ts, ta):
        count = reader.uint()
        total_controls += count
        if total_controls > _MAX_CONTROLS:
            raise FaceGenError("CTL linear control count exceeds supported limit")
        if count * (dimension * 4 + 4) > len(data) - reader.offset:
            raise FaceGenError("CTL linear count exceeds available file length")
        group = []
        for _ in range(count):
            axis = reader.floats(dimension)
            label_size = reader.uint()
            if label_size > _MAX_LABEL_BYTES:
                raise FaceGenError("CTL label exceeds supported byte limit")
            group.append(LinearControl(axis, reader.bytes(label_size)))
        groups.append(tuple(group))

    optional_bytes = 2 * (combined_size + combined_size ** 2) * 4
    remaining = len(data) - reader.offset
    older_bytes = fixed_floats * 4
    if remaining == older_bytes:
        newer = False
    elif optional_bytes and remaining == older_bytes + optional_bytes:
        newer = True
    else:
        raise FaceGenError("CTL tail is truncated or contains unsupported trailing data")

    def paired() -> PairedOffsetControl:
        return PairedOffsetControl(reader.floats(gs), reader.floats(1)[0],
                                   reader.floats(ts), reader.floats(1)[0])

    races = tuple(RaceControls(race, paired(), paired()) for race in RACE_GROUPS)
    race_morphs = tuple(RaceMorphControl(source, target, reader.floats(gs),
                                        reader.floats(ts), reader.floats(1)[0])
                        for source in RACE_GROUPS for target in RACE_GROUPS
                        if source != target)

    def combined() -> CombinedDensity:
        return CombinedDensity(reader.floats(combined_size),
                               tuple(reader.floats(combined_size)
                                     for _ in range(combined_size)))

    densities = tuple(RaceDensity(race, combined(), reader.floats(gs * gs),
                                  reader.floats(ts * ts)) for race in RACE_GROUPS)
    male, female = (combined(), combined()) if newer else (None, None)
    if reader.offset != len(data):
        raise FaceGenError("Unsupported trailing CTL data")
    return Controls(geometry_basis, texture_basis, gs, ga, ts, ta,
                    *groups, races, race_morphs, densities, male, female)


def validate_geometry_basis(controls: Controls, geometry_basis: int,
                            symmetric_count: int, asymmetric_count: int) -> None:
    """Require a geometry basis identity/count match before pairing with EGM."""
    actual = (controls.geometry_basis, controls.geometry_symmetric_size,
              controls.geometry_asymmetric_size)
    if actual != (geometry_basis, symmetric_count, asymmetric_count):
        raise FaceGenError("CTL geometry basis or mode counts do not match EGM")
