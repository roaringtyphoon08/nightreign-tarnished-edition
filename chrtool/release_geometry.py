"""Original geometry reconstruction helpers; inputs come from owned games."""
import struct

def selected_maps(data, tri_name, vertex_count, counts, selected):
    """Read exact selected position maps; leave unsupported auxiliary data opaque.

    Unlike the general F2TR parser, this explicitly admits opaque auxiliary
    pointers ONLY in unselected meshes. It never interprets or copies them.
    """
    if not isinstance(data, bytes) or len(data)<24 or data[:6]!=b'F2TR\0\0':
        raise ValueError('Invalid F2TR header')
    version,zero,header,n,record,extras,extra_size = struct.unpack_from('<7H',data,6)
    if (version,zero,header,record,extra_size)!=(4,0,24,40,24) or data[20:24]!=bytes(4):
        raise ValueError('Unsupported F2TR schema')
    if n!=len(counts) or not 0<n<=64 or extras>5 or not selected or len(set(selected))!=len(selected):
        raise ValueError('Invalid F2TR inventory')
    if any(type(i)!=int or not 0<=i<n for i in selected) or not 0<vertex_count<=100000:
        raise ValueError('Invalid selected mesh/vertex count')
    table_end=24+n*40+extras*24
    if table_end>len(data): raise ValueError('Truncated F2TR tables')
    maps={}; auxiliary=[]
    for i,count in enumerate(counts):
        name,indices,aux_a,aux_b,stored=struct.unpack_from('<5Q',data,24+40*i)
        if type(count)!=int or not 0<count<=100000 or stored!=count:
            raise ValueError('F2TR count mismatch')
        if name<table_end or name%2 or name>=len(data)-1:
            raise ValueError('Invalid F2TR name pointer')
        end=name
        while end+2<=len(data) and data[end:end+2]!=bytes(2):
            end+=2
            if end-name>8192: raise ValueError('Oversized F2TR name')
        if end+2>len(data) or data[name:end].decode('utf-16-le')!=tri_name:
            raise ValueError('F2TR resource mismatch')
        if indices<table_end or indices%2 or count*2>len(data)-indices:
            raise ValueError('F2TR index bounds')
        values=struct.unpack_from('<'+str(count)+'h',data,indices)
        if any(not 0<=v<vertex_count for v in values): raise ValueError('F2TR index out of bounds')
        for pointer in (aux_a,aux_b):
            if pointer and (pointer<table_end or pointer%4 or pointer>=len(data)):
                raise ValueError('Opaque auxiliary pointer outside file')
        if i in selected:
            if aux_a or aux_b: raise ValueError('Selected auxiliary format unsupported')
            maps[i]=values
        elif aux_a or aux_b:
            auxiliary.append(dict(meshIndex=i,firstPointer=aux_a,secondPointer=aux_b,
                interpretation='opaque; unselected and unmodified'))
    return maps,auxiliary
