"""Prepare caller-owned inputs for the original native coefficient component.

No game-derived tables are embedded. This module neither loads a library nor
hooks the game. Layout v1 intentionally rejects unverified CTL dimensions.
"""
from collections.abc import Mapping
from .facegen import FaceGenError
from .facegen_controls import Controls
from .facegen_input import CoefficientLimits, RANGE_FIELDS, _f32


def prepare_native_data(data: Controls, minimum: Mapping[str, float], maximum: Mapping[str, float],
                        asymmetric_min: float, asymmetric_max: float,
                        limits: CoefficientLimits) -> tuple[float, ...]:
    if (data.geometry_symmetric_size, data.geometry_asymmetric_size,
            data.texture_symmetric_size, data.texture_asymmetric_size) != (50, 30, 50, 0):
        raise FaceGenError('Native v1 requires the verified 50/30/50/0 basis dimensions')
    if tuple(len(getattr(data, name)) for name in ('geometry_symmetric', 'geometry_asymmetric',
                                                'texture_symmetric', 'texture_asymmetric')) != (61, 26, 36, 0):
        raise FaceGenError('Native v1 control counts differ from the inspected ER format')
    pairs = [p for p in data.race_controls if p.race == 'All']
    densities = [d for d in data.race_densities if d.race == 'All']
    if len(pairs) != 1 or len(densities) != 1:
        raise FaceGenError('Expected one All-races pair and density')
    pair, density = pairs[0], densities[0]
    result = []
    try:
        for ranges, asym in ((minimum, asymmetric_min), (maximum, asymmetric_max)):
            result.extend(ranges[field] for field in RANGE_FIELDS)
            result.extend([asym] * 26 + [0.0])
    except KeyError as exc:
        raise FaceGenError(f'Missing FaceRangeParam field: {exc.args[0]}') from exc
    for name, size in (('geometry_symmetric', 50), ('geometry_asymmetric', 30), ('texture_symmetric', 50)):
        for control in getattr(data, name):
            if len(control.axis) != size:
                raise FaceGenError('Native control axis dimensions differ')
            result.extend(control.axis)
    for component in ('geometry', 'texture'):
        for control in (pair.age, pair.gender):
            axis = getattr(control, component + '_axis')
            if len(axis) != 50:
                raise FaceGenError('Native offset-control axis dimensions differ')
            result.extend(axis)
            result.append(getattr(control, component + '_offset'))
    if len(density.combined.mean) != 100 or len(density.geometry_density_values) != 2500:
        raise FaceGenError('Native density dimensions differ')
    result.extend(density.combined.mean[:50])
    result.extend(density.geometry_density_values)
    result.extend((*limits.age, *limits.gender, limits.caricature_minimum, *limits.geometry, *limits.texture))
    if len(result) != 8649:
        raise FaceGenError('Native input layout size mismatch')
    return tuple(map(_f32, result))
