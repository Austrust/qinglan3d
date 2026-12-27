"""Generate deterministic mesh importer samples in the supplied directory."""
import argparse
import json
from pathlib import Path
import struct
import zipfile


def write_samples(out):
    out.mkdir(parents=True, exist_ok=True)

    def text(name, value):
        (out / name).write_text(value, encoding='utf-8')

    # The diagonal is coplanar. Only the four boundary edges should be shown.
    corners = [(0, 0, 0), (20, 0, 0), (20, 10, 0), (0, 10, 0)]
    binary = bytearray(struct.pack('<80sI', b'solid binary', 2))
    ascii_stl = 'solid plate\n'
    for i in (1, 2):
        tri = (corners[0], corners[i], corners[i + 1])
        binary.extend(struct.pack('<12fH', 0, 0, 0, *tri[0], *tri[1], *tri[2], 0xfc00))
        ascii_stl += '  facet normal 0 0 1\n    outer loop\n'
        for point in tri:
            ascii_stl += '      vertex %d %d %d\n' % point
        ascii_stl += '    endloop\n  endfacet\n'
    (out / 'binary.stl').write_bytes(binary)
    text('ascii.stl', ascii_stl + 'endsolid plate\n')
    coords = ['%d %d %d' % p for p in corners]
    text('plate.off', 'OFF\n4 1 0\n' + '\n'.join(coords) + '\n4 0 1 2 3\n')
    text('plate.mtl', 'newmtl Orange\nKd 1 0.4 0.1\n')
    text('plate.obj', 'mtllib plate.mtl\no Plate\n' + ''.join(f'v {v}\n' for v in coords)
         + 'usemtl Orange\nf 1 2 3 4\n')
    text('lines.obj', 'o Line\nv 0 0 0\nv 20 0 0\nv 20 10 0\nl 1 2 3\n')
    text('plate.ply', '''ply
format ascii 1.0
element vertex 4
property float x
property float y
property float z
property uchar red
property uchar green
property uchar blue
element face 1
property list uchar int vertex_indices
end_header
''' + ''.join(f'{v} 50 160 230\n' for v in coords) + '4 0 1 2 3\n')
    text('line.dxf', '0\nSECTION\n2\nENTITIES\n0\nLINE\n8\n0\n10\n0\n20\n0\n30\n0\n'
         '11\n20\n21\n10\n31\n0\n0\nENDSEC\n0\nEOF\n')
    text('plate.x3d', '''<?xml version="1.0"?>
<X3D profile="Interchange" version="3.3"><Scene><Shape><Box size="2 1 1"/></Shape></Scene></X3D>''')
    text('plate.dae', '''<?xml version="1.0"?>
<COLLADA xmlns="http://www.collada.org/2005/11/COLLADASchema" version="1.4.1">
<asset><unit name="millimeter" meter="0.001"/><up_axis>Y_UP</up_axis></asset>
<library_geometries><geometry id="plate"><mesh><source id="pos">
<float_array id="xyz" count="9">0 0 0 20 0 0 0 10 0</float_array>
<technique_common><accessor source="#xyz" count="3" stride="3"><param name="X" type="float"/>
<param name="Y" type="float"/><param name="Z" type="float"/></accessor></technique_common></source>
<vertices id="verts"><input semantic="POSITION" source="#pos"/></vertices>
<triangles count="1"><input semantic="VERTEX" source="#verts" offset="0"/><p>0 1 2</p></triangles>
</mesh></geometry></library_geometries><library_visual_scenes><visual_scene id="root">
<node id="part"><instance_geometry url="#plate"/></node></visual_scene></library_visual_scenes>
<scene><instance_visual_scene url="#root"/></scene></COLLADA>''')

    def chunk(tag, contents):
        return struct.pack('<HI', tag, len(contents) + 6) + contents

    vertices = chunk(0x4110, struct.pack('<H9f', 3, 0, 0, 0, 20, 0, 0, 0, 10, 0))
    faces = chunk(0x4120, struct.pack('<5H', 1, 0, 1, 2, 7))
    part = chunk(0x4000, b'Plate\0' + chunk(0x4100, vertices + faces))
    (out / 'plate.3ds').write_bytes(chunk(0x4d4d, chunk(0x3d3d, part)))
    text('plate.fbx', '''; FBX 7.4.0 project file
FBXHeaderExtension: {
    FBXHeaderVersion: 1003
    FBXVersion: 7400
}
Objects: {
    Geometry: 1, "Geometry::Plate", "Mesh" {
        Vertices: *9 {
            a: 0,0,0,20,0,0,0,10,0
        }
        PolygonVertexIndex: *3 {
            a: 0,1,-3
        }
    }
    Model: 2, "Model::Plate", "Mesh" {
        Version: 232
    }
}
Connections: {
    C: "OO",1,2
    C: "OO",2,0
}
''')
    data = struct.pack('<9f', 0, 0, 0, 0.02, 0, 0, 0, 0.01, 0)
    scene = {
        'asset': {'version': '2.0'}, 'scene': 0, 'scenes': [{'nodes': [0, 1]}],
        'nodes': [{'mesh': 0, 'name': 'A'}, {'mesh': 0, 'name': 'B', 'translation': [0.03, 0, 0]}],
        'meshes': [{'primitives': [{'attributes': {'POSITION': 0}}]}],
        'accessors': [{'bufferView': 0, 'componentType': 5126, 'count': 3, 'type': 'VEC3',
                       'min': [0, 0, 0], 'max': [0.02, 0.01, 0]}],
        'bufferViews': [{'buffer': 0, 'byteLength': len(data)}],
        'buffers': [{'byteLength': len(data), 'uri': 'plate.bin'}],
    }
    (out / 'plate.bin').write_bytes(data)
    text('pair.gltf', json.dumps(scene))
    del scene['buffers'][0]['uri']
    header = json.dumps(scene).encode()
    header += b' ' * (-len(header) % 4)
    (out / 'pair.glb').write_bytes(struct.pack('<4s4I', b'glTF', 2, 28 + len(header) + len(data),
                                              len(header), 0x4e4f534a) + header
                                   + struct.pack('<II', len(data), 0x004e4942) + data)
    with zipfile.ZipFile(out / 'pair.3mf', 'w') as archive:
        def entry(name, value):
            archive.writestr(zipfile.ZipInfo(name), value, compress_type=zipfile.ZIP_DEFLATED)

        entry('[Content_Types].xml', '''<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">
<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>
<Default Extension="model" ContentType="application/vnd.ms-package.3dmanufacturing-3dmodel+xml"/></Types>''')
        entry('_rels/.rels', '''<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">
<Relationship Target="/3D/3dmodel.model" Id="rel0" Type="http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel"/></Relationships>''')
        entry('3D/3dmodel.model', '''<model unit="centimeter" xmlns="http://schemas.microsoft.com/3dmanufacturing/core/2015/02">
<resources><object id="1" type="model" name="Plate"><mesh><vertices>
<vertex x="0" y="0" z="0"/><vertex x="2" y="0" z="0"/><vertex x="0" y="1" z="0"/>
</vertices><triangles><triangle v1="0" v2="1" v3="2"/></triangles></mesh></object></resources>
<build><item objectid="1"/><item objectid="1" transform="1 0 0 0 1 0 0 0 1 3 0 0"/></build></model>''')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    write_samples(parser.parse_args().output)
