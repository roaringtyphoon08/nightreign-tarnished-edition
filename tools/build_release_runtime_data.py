"""Rebuild release geometry from extracted original assets, without captures."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import stat
import struct
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from chrtool.facegen import parse_egm, parse_tri, parse_f2tr_v4
from chrtool.facegen_controls import parse_ctl
from chrtool.facegen_input import CoefficientLimits
from chrtool.facegen_native import prepare_native_data
from chrtool.release_geometry import selected_maps

CONFIG_SHA = 'e1907fedfe1bc7f88da5b9aedcbbf8f43ecfd202dd8a97a2b6dd30e4127a9229'
sha = lambda b: hashlib.sha256(b).hexdigest()
flatten = lambda rows: tuple(v for row in rows for v in row)

def plain(path):
    path = path.absolute()
    for p in (path, *path.parents):
        if p.is_symlink() or (p.exists() and getattr(p.stat(), 'st_file_attributes', 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT):
            raise ValueError('Reparse path refused')
    return path

def pack(sections):
    result = bytearray()
    for name, fmt, values in sections:
        values = tuple(values)
        if len(values) > 2_097_152 or (fmt == 'f' and not all(math.isfinite(v) for v in values)):
            raise ValueError('Invalid geometry section: ' + name)
        result.extend(bytes((-len(result)) % 16))
        result.extend(struct.pack('<' + str(len(values)) + fmt, *values))
    if len(result) > 8 * 1024 * 1024:
        raise ValueError('Dataset exceeds limit')
    return bytes(result)

def control_order():
    """Use versioned installer configuration without opening a game executable."""
    raw = plain(ROOT/'data/face-control-config.json').read_bytes()
    if sha(raw) != CONFIG_SHA:
        raise ValueError('Installer facial configuration is missing or damaged')
    config = json.loads(raw)
    if config['schemaVersion'] != 1:
        raise ValueError('Unsupported facial configuration schema')
    values = config['limits']
    limits = CoefficientLimits(tuple(values['age']), tuple(values['gender']),
        values['caricature_minimum'], tuple(values['geometry']), tuple(values['texture']))
    return tuple(config['controlOrder']), limits, *config['asymmetricRange']

def build(inputs, output):
    inputs, output = plain(inputs), plain(output)
    if output.exists() or output.is_relative_to(inputs):
        raise ValueError('Choose fresh output outside sources')
    plan = json.loads((ROOT/'data/release-geometry-227.json').read_text())
    dispatch, limits, amin, amax = control_order()
    ranges = {r['id']:r['fields'] for r in json.loads(plain(inputs/'ranges.json').read_text())}
    coefficient = prepare_native_data(parse_ctl(plain(inputs/'si.ctl').read_bytes()), ranges[1], ranges[2], amin, amax, limits)
    written = []
    for row in plan['records']:
        part = row['part']; folder = plain(inputs/part)
        raw = {ext:plain(folder/(part.upper()+'.'+ext)).read_bytes() for ext in ('egm','tri','flver2tri')}
        e,t = parse_egm(raw['egm']),parse_tri(raw['tri'])
        if (e.symmetric_count,e.asymmetric_count,e.geometry_basis,e.vertex_count) != (50,30,2001060901,len(t.vertices)):
            raise ValueError('Unexpected geometry basis')
        maps,_ = selected_maps(raw['flver2tri'],part.upper()+'.tri',e.vertex_count,row['meshCounts'],row['selected'])
        gather=[];layout=[];cursor=0
        for index in row['selected']:
            count=row['meshCounts'][index];cursor=(cursor+15)//16*16
            layout.extend((index,count,len(gather),cursor,count*12));gather.extend(maps[index]);cursor+=count*12
        sections=[('basePositions','f',flatten(t.vertices)),('expandedModes','f',flatten(v for mode in e.modes for v in mode)),
            ('triangles','I',flatten(t.triangles)),('quads','I',flatten(t.quads)),('gatherIndices','I',gather),('selectedLayout','I',layout)]
        if row['path']=='natives/face-runtime-data.bin':
            mapping=parse_f2tr_v4(raw['flver2tri'],{part.upper()+'.tri':e.vertex_count},row['meshCounts'])
            records=[];groups=[]
            for group in sorted(mapping.extras,key=lambda g:g.identifier):
                groups.extend((group.identifier,len(records),len(group.records)));records.extend(group.records)
            sections=[('coefficientData','f',coefficient),('controlOrder','H',dispatch),*sections,
                ('sourceLayout','I',flatten(plan['baseSourceLayout'])),('attachmentBaselines','f',flatten(r[:3] for r in records)),
                ('attachmentIndices','I',[r[3] for r in records]),('attachmentGroups','I',groups),
                ('sumSeed','f',(0,0,0,0)),('scaleSeed','f',(1,1,1,1))]
        encoded=pack(sections)
        if len(encoded)!=row['size'] or sha(encoded)!=row['sha256']:
            raise ValueError('Reconstructed geometry differs: '+row['path'])
        relative=Path(row['path'])
        if relative.is_absolute() or '..' in relative.parts or relative.parts[0]!='natives':
            raise ValueError('Unsafe dataset destination')
        path=plain(output/relative);path.parent.mkdir(parents=True,exist_ok=True)
        with path.open('xb') as f:f.write(encoded)
        written.append(row['path'])
    print(f'Reconstructed and hash-verified all {len(written)} geometry datasets')

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--inputs',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();build(a.inputs,a.output)
