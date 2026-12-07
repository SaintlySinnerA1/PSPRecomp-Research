# Dragon Age: Origins file formats (as read by host/mod_dao.cpp)

Worked out from the PC release's files; all little-endian. Only what the
importer needs is listed.

## ERF / RIM archives

* `ERF V2.0` (also `.rim`): magic is 8 UTF-16 chars, u32 file count at 16,
  table at 32. Entry = 72 bytes: name (32 UTF-16 chars, NUL-padded), u32
  offset, u32 size. Names carry their extension (`cn_bdy_ogra_0.mmh`).
* `ERF V2.2`: table at 56, 76-byte entries (name, offset, packed size,
  unpacked size). Header u32 flags at 32: bits 4-7 encryption, 29-31
  compression. Only unencrypted, uncompressed ones are read.
* Textures are in `packages/core/textures/high/texturepack.erf`; models in
  `data/modelhierarchies.erf`, `modelmeshdata.erf`, `materialobjects.erf`,
  `anims.erf`.

## GFF 4.0

Header (28 bytes): `GFF `, `V4.0`, platform `PC  `, file type fourcc
(`MMH `, `MESH`, `ANIM`...), version, u32 struct count, u32 data offset.
Then struct definitions (16 bytes: fourcc type, field count, field offset,
struct size) and fields (12 bytes: u32 label, u16 type, u16 flags, u32
offset in the struct).

* Flags: 0x8000 list, 0x4000 struct (type = struct index), 0x2000
  reference (u32 offset from the data start, 0xFFFFFFFF = null).
* Type 0xFFFF is generic: 8 bytes, u32 (type | flags << 16) and a u32
  reference to the value.
* A list is a u32 reference to `u32 count` and the elements (8 bytes each
  for generic, 4 for references, struct size for structs).
* Strings (type 14): reference to `u32 chars (with NUL)` + UTF-16.
* Basic types: 0 u8, 1 s8, 2 u16, 3 s16, 4 u32, 5 s32, 6 u64, 7 s64,
  8 f32, 9 f64, 10 Vector3f, 12 Vector4f, 13 Quaternion, 15 Color4f,
  16 Matrix4x4. A list of u8 is raw bytes (vertex / index buffers).

## MMH (model hierarchy)

Root `mdlh`: 6000 name, 6005 the `.msh` file. 6999 = children (generic list)
holding `node`, `mshh`, `trsl`, `rota`, `xprt`...

* `node`: 6000 name, 6254 bone index (s32), children 6999. Its `trsl`
  (6047 Vector4f) and `rota` (6048 Quaternion x, y, z, w) children are the
  local bind transform. `xprt` children (6052) name the animation tracks
  that drive it (`lowerback_rotation`, `root_translation`).
* `mshh` (a mesh): 6000 name, 6001 MAO material, 6006 chunk name in the
  MSH, 6255 bones used (list of u32 bone indices; vertex blend indices
  index into this list).
* Z is up, units are metres, creatures face +Y. The importer turns this into
  Y up, front +Z with (x, y, z) -> (-x, z, y).

## MSH (mesh data)

Root `mesh`: 8021 chunks, 8022 vertex bytes, 8023 index bytes. `chnk`:
2 name, 8000 vertex size, 8001 vertex count, 8002 index count, 8003
primitive (0 = triangle list), 8004 index format (0 = 16-bit), 8005 base
vertex, 8006 vertex byte offset, 8009 start index, 8025 declarations.
`decl`: 8026 stream (-1 ends), 8027 offset, 8028 D3DDECLTYPE, 8029 usage
(0 position, 1 blend weight, 2 blend indices, 3 normal, 5 texcoord), 8030
usage index. Creature vertices are 52 bytes: position half4, uv half2,
tangent / binormal / normal half4, weights half4, indices short4.

## MAO (material)

XML. `<Material Name="Character.mat">` names the shader;
`<Texture Name="mml_tDiffuse" ResName="x.dds">` the diffuse map (others:
mml_tNormalMap, mml_tSpecularMask).

## ANI (animation)

Root `anim`: 4005 tracks, 4006 name, 4009 length in seconds. Track `node`:
4000 target (an `xprt` name), 4001 kind, 4004 generic -> `list` struct
whose 4004 holds the keys. Key time 4035 is u16, 0..65535 over the length.

* `vec3` keys (translation): 4036/4037/4038 floats, offsets from the bind
  position.
* `quat` keys (rotation), "smallest three": the largest component is
  dropped and rebuilt from the unit length; the other three are offset
  binary over +-1/sqrt(2), in x, y, z, w order without the dropped one.
  * u64 (track kind 4): bits 63-43, 42-22 (21 bits each), 21-2 (20 bits),
    bits 1-0 = index of the dropped component. Identity =
    0x8000040000200003.
  * u32 (track kind 2): bits 31-22, 21-12, 11-2 (10 bits each), bits 1-0
    the index. Identity = 0x80200803.
