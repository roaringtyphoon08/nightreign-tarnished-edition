"""Decode the verified FACE v4 control block, without engine state or writes.

This produces named control values, not EGM basis coefficients. Range values
come from the user's FaceRangeParam rows; no extracted tables are embedded.
See research/creator-investigation.md for the native comparison and limits.
"""
from dataclasses import dataclass
import math
import struct
from collections.abc import Mapping, Sequence

from .facegen import FaceGenError
from .facegen_controls import Controls


RANGE_FIELDS = ("age", "gender", "caricatureGeometry", "caricatureTexture") + tuple(
    f"faceGeoData{i:02d}" for i in range(61)) + tuple(
    f"faceTexData{i:02d}" for i in range(36))


@dataclass(frozen=True)
class FaceControls:
    age: float
    gender: float
    caricature_geometry: float
    caricature_texture: float
    geometry_symmetric: tuple[float, ...]
    texture_symmetric: tuple[float, ...]
    geometry_asymmetric: tuple[float, ...]
    texture_asymmetric: tuple[float, ...]


@dataclass(frozen=True)
class BasisCoordinates:
    geometry_symmetric: tuple[float, ...]
    geometry_asymmetric: tuple[float, ...]
    texture_symmetric: tuple[float, ...]
    texture_asymmetric: tuple[float, ...]


@dataclass(frozen=True)
class CoefficientLimits:
    age: tuple[float, float]
    gender: tuple[float, float]
    caricature_minimum: float
    geometry: tuple[float, float]
    texture: tuple[float, float]


def _f32(value: float) -> float:
    try:
        result = struct.unpack('<f', struct.pack('<f', value))[0]
    except (OverflowError, TypeError, struct.error) as exc:
        raise FaceGenError('Control conversion exceeds finite float32') from exc
    if not math.isfinite(result):
        raise FaceGenError('Nonfinite control conversion')
    return result


def decode_face_controls(face: bytes, minimum: Mapping[str, float],
                         maximum: Mapping[str, float], *,
                         byte_min: int, byte_max: int,
                         asymmetric_min: float, asymmetric_max: float) -> FaceControls:
    """Convert FACE v4 bytes to the 4/61/36/26/1 native control groups.

    Explicit scalar endpoints avoid assuming mutable engine globals. Require
    complete parameter rows instead of silently reproducing missing-data zero
    fallbacks. Reversed ranges are valid. Every arithmetic step rounds to
    float32, matching the observed scalar operations; runtime parity is still
    an acceptance test, not established by this offline implementation.
    """
    if len(face) != 0x120 or struct.unpack_from('<I', face, 4)[0] != 4:
        raise FaceGenError('Expected an exact FACE v4 record (0x120 bytes)')
    if type(byte_min) is not int or type(byte_max) is not int or not 0 <= byte_min < byte_max <= 255:
        raise FaceGenError('Invalid byte range')
    if any(not byte_min <= b <= byte_max for b in face[0x2c:0xac]):
        raise FaceGenError('FACE control is outside the configured byte range')
    try:
        lows = tuple(_f32(minimum[key]) for key in RANGE_FIELDS)
        highs = tuple(_f32(maximum[key]) for key in RANGE_FIELDS)
    except KeyError as exc:
        raise FaceGenError(f'Missing FaceRangeParam field: {exc.args[0]}') from exc
    lo_asym, hi_asym = _f32(asymmetric_min), _f32(asymmetric_max)
    lows += (lo_asym,) * 26 + (0.0,)
    highs += (hi_asym,) * 26 + (0.0,)
    width = _f32(byte_max - byte_min)
    values = tuple(_f32(_f32(_f32(_f32(b - byte_min) * _f32(hi - lo)) / width) + lo)
                   for b, lo, hi in zip(face[0x2c:0xac], lows, highs))
    return FaceControls(*values[:4], values[4:65], values[65:101],
                        values[101:127], values[127:])


def project_linear_control(coefficients: Sequence[float], axis: Sequence[float],
                           target: float) -> tuple[float, ...]:
    """Apply one ordered linear control to basis coordinates.

    The observed projection is x + axis * (target - dot(axis, x)). Axes must
    come from matching control data; they are not normalized here. Applying
    nonorthogonal controls in a different order can change the final face.
    Age/gender/caricature and the game's ordered dispatch are separate stages.
    """
    if len(coefficients) != len(axis) or not coefficients:
        raise FaceGenError('Control axis and coefficient dimensions must match')
    values, direction = tuple(map(_f32, coefficients)), tuple(map(_f32, axis))
    value = _f32(target)
    dot = 0.0
    for a, x in zip(direction, values):
        dot = _f32(_f32(a * x) + dot)
    residual = _f32(value - dot)
    return tuple(_f32(_f32(a * residual) + x) for a, x in zip(direction, values))


def project_ordered_controls(initial: BasisCoordinates, values: FaceControls,
                             data: Controls, dispatch: Sequence[int]) -> BasisCoordinates:
    """Apply the ER linear-control dispatch pass to explicitly supplied seeds.

    Dispatch words are extracted locally from a supported installed executable;
    no game table is embedded here. Each word encodes a group and control index.
    Index 255 is a native no-op. Unknown groups/indices fail closed rather than
    partially applying corrupt input. All work is immutable and transactional.

    This is the pass *after* age/gender/caricature initialization. Callers must
    supply those coordinates separately. No default seed or final coefficient
    clamp is assumed; this function alone does not reconstruct an ER template.
    """
    if len(dispatch) > 4096:
        raise FaceGenError('Control dispatch exceeds supported limit')
    names = ('geometry_symmetric', 'geometry_asymmetric', 'texture_symmetric', 'texture_asymmetric')
    groups = {tag: name for tag, name in zip((0x300, 0x400, 0x500, 0x600), names)}
    result = {}
    for name in names:
        coordinates = tuple(map(_f32, getattr(initial, name)))
        size = getattr(data, name + '_size')
        if len(coordinates) != size:
            raise FaceGenError(f'Initial {name} dimensions do not match CTL')
        result[name] = coordinates
    for word in dispatch:
        if type(word) is not int or not 0 <= word <= 0xffff:
            raise FaceGenError('Invalid control dispatch word')
        index, tag = word & 0xff, word & 0xff00
        if index == 0xff:
            continue
        name = groups.get(tag)
        if name is None:
            raise FaceGenError(f'Unsupported control group: {tag:#x}')
        axes, targets = getattr(data, name), getattr(values, name)
        if index >= len(axes) or index >= len(targets):
            raise FaceGenError(f'Control index {index} exceeds {name} inputs')
        result[name] = project_linear_control(result[name], axes[index].axis, targets[index])
    return BasisCoordinates(**result)


def _dot(left: Sequence[float], right: Sequence[float]) -> float:
    if len(left) != len(right) or not left:
        raise FaceGenError('Vector dimensions must match and be nonzero')
    total = 0.0
    for a, b in zip(left, right):
        total = _f32(total + _f32(_f32(a) * _f32(b)))
    return total


def _bounds(value: Sequence[float]) -> tuple[float, float]:
    if len(value) != 2:
        raise FaceGenError('Expected two scalar limits')
    low, high = map(_f32, value)
    if low > high:
        raise FaceGenError('Reversed coefficient limits')
    return low, high


def _squared_norm(vector: Sequence[float]) -> float:
    # ER squares in float32 but accumulates norms in float64, unlike its dot
    # products. Keep the sequential addition explicit (Python sum may compensate).
    total = 0.0
    for value in vector:
        total += _f32(_f32(value) * _f32(value))
    return _f32(total)


def _paired_correction(coordinates, axes, offsets, targets, bounds):
    """Solve the two coupled offset controls through their inverse Gram matrix."""
    a, b = axes
    g00, g01, g10, g11 = _dot(a, a), _dot(a, b), _dot(b, a), _dot(b, b)
    determinant = _f32(_f32(g00 * g11) - _f32(g01 * g10))
    if determinant <= 0:
        raise FaceGenError('Age/gender axes are singular or ill-conditioned')
    inverse = _f32(1.0 / determinant)
    matrix = (_f32(g11 * inverse), _f32(-g01 * inverse),
              _f32(-g10 * inverse), _f32(g00 * inverse))
    residuals = tuple(_f32(min(max(_f32(target), low), high) -
                          _f32(_dot(axis, coordinates) + _f32(offset)))
                      for axis, offset, target, (low, high) in zip(axes, offsets, targets, bounds))
    r0, r1 = residuals
    amounts = (_f32(_f32(r1 * matrix[1]) + _f32(r0 * matrix[0])),
               _f32(_f32(r1 * matrix[3]) + _f32(r0 * matrix[2])))
    for axis, amount in zip(axes, amounts):
        coordinates = tuple(_f32(x + _f32(a * amount)) for x, a in zip(coordinates, axis))
    return coordinates


def _age_gender(coordinates, age, gender, targets, bounds):
    axes, offsets = (age[0], gender[0]), (age[1], gender[1])
    if any(len(axis) != len(coordinates) for axis in axes):
        raise FaceGenError('Age/gender dimensions do not match the coefficient vector')
    # Native execution sets age while preserving measured gender, then sets
    # gender while preserving measured age. A single solve rounds differently.
    current_gender = _f32(_dot(axes[1], coordinates) + _f32(offsets[1]))
    coordinates = _paired_correction(coordinates, axes, offsets, (targets[0], current_gender), bounds)
    current_age = _f32(_dot(axes[0], coordinates) + _f32(offsets[0]))
    return _paired_correction(coordinates, axes, offsets, (current_age, targets[1]), bounds)


def _geometry_caricature(coordinates, age_axis, gender_axis, mean, density, target, minimum):
    n = len(coordinates)
    if n <= 2 or len(mean) != n or len(density) != n * n:
        raise FaceGenError('Caricature density dimensions are invalid')
    def normalize(vector):
        magnitude = _f32(math.sqrt(_squared_norm(vector)))
        if magnitude <= 0:
            raise FaceGenError('Caricature control axis has zero magnitude')
        scale = _f32(1.0 / magnitude)
        return tuple(_f32(value * scale) for value in vector)
    u = normalize(age_axis)
    overlap = _dot(gender_axis, u)
    v = normalize(tuple(_f32(g - _f32(a * overlap)) for g, a in zip(gender_axis, u)))
    centered = tuple(_f32(x - _f32(m)) for x, m in zip(coordinates, mean))
    # The native magnitude helper projects sequentially, whereas its restore
    # helper forms both projections from the original centered vector.
    measured = centered
    preserved = (0.0,) * n
    for axis in (u, v):
        amount = _dot(axis, measured)
        measured = tuple(_f32(x - _f32(a * amount)) for x, a in zip(measured, axis))
        amount = _dot(axis, centered)
        preserved = tuple(_f32(x + _f32(a * amount)) for x, a in zip(preserved, axis))
    transformed = tuple(_dot(density[i * n:(i + 1) * n], measured) for i in range(n))
    magnitude = _f32(_f32(math.sqrt(_squared_norm(transformed))) / _f32(math.sqrt(n - 2)))
    if magnitude <= 0:
        return coordinates
    scale = _f32(max(_f32(minimum), _f32(target)) / magnitude)
    residual = tuple(_f32(x - p) for x, p in zip(centered, preserved))
    return tuple(_f32(_f32(_f32(r * scale) + p) + _f32(m))
                 for r, p, m in zip(residual, preserved, mean))


def generate_basis(values: FaceControls, data: Controls, dispatch: Sequence[int],
                   limits: CoefficientLimits) -> BasisCoordinates:
    """Reproduce the observed ER coefficient stages from locally extracted data.

    Geometry/texture coordinates are computed; no mesh, texture or game state is
    written. Native reference-output parity remains a separate verification.
    Supported path is ER's race-zero ('All') pass and scalar-column vectors.
    """
    age_bounds, gender_bounds = _bounds(limits.age), _bounds(limits.gender)
    geometry_bounds, texture_bounds = _bounds(limits.geometry), _bounds(limits.texture)
    if _f32(limits.caricature_minimum) <= 0:
        raise FaceGenError('Caricature minimum must be positive')
    pairs = [pair for pair in data.race_controls if pair.race == 'All']
    densities = [density for density in data.race_densities if density.race == 'All']
    if len(pairs) != 1 or len(densities) != 1:
        raise FaceGenError('Expected exactly one All-races control pair and density')
    if len(values.geometry_asymmetric) != len(data.geometry_asymmetric):
        raise FaceGenError('Asymmetric controls do not match CTL')
    asymmetric = (0.0,) * data.geometry_asymmetric_size
    for value, axis in zip(values.geometry_asymmetric, data.geometry_asymmetric):
        asymmetric = project_linear_control(asymmetric, axis.axis, value)
    pair, density = pairs[0], densities[0]
    outputs = {}
    for component in ('geometry', 'texture'):
        size = getattr(data, component + '_symmetric_size')
        age = (getattr(pair.age, component + '_axis'), getattr(pair.age, component + '_offset'))
        gender = (getattr(pair.gender, component + '_axis'), getattr(pair.gender, component + '_offset'))
        outputs[component] = _age_gender((0.0,) * size, age, gender,
            (values.age, values.gender), (age_bounds, gender_bounds))
    outputs['geometry'] = _geometry_caricature(outputs['geometry'], pair.age.geometry_axis,
        pair.gender.geometry_axis, density.combined.mean[:data.geometry_symmetric_size],
        density.geometry_density_values, values.caricature_geometry, limits.caricature_minimum)
    state = project_ordered_controls(BasisCoordinates(outputs['geometry'], asymmetric,
        outputs['texture'], (0.0,) * data.texture_asymmetric_size), values, data, dispatch)
    def clamp(vector, bounds):
        return tuple(min(max(x, bounds[0]), bounds[1]) for x in vector)
    return BasisCoordinates(clamp(state.geometry_symmetric, geometry_bounds), state.geometry_asymmetric,
                            clamp(state.texture_symmetric, texture_bounds), state.texture_asymmetric)
