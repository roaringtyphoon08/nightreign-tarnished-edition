// Original bounded offline creator-body converter. No game hooks or calls.
using System.Buffers.Binary;
using System.Numerics;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using SoulsFormats;

internal static class Program
{
    private const string PlanSha = "14257272403d90196dd7e1d8766ec586d40b6aee4b4e1c90b5a636e09f858e44";
    private static readonly JsonSerializerOptions JsonOptions = new() { IncludeFields = true, WriteIndented = true };
    private static int checks;
    public static int Main(string[] args)
    {
        try
        {
            if (args.Length == 7 && args[0] == "release-bodies") return ReleaseBodies.Run(args);
            Require(args.Length == 4 && args[0] == "convert", "convert <NR-game> <pinned-plan> <fresh-private-output>");
            string repo = Repository(), game = Path.GetFullPath(args[1]), planPath = Path.GetFullPath(args[2]), output = Path.GetFullPath(args[3]);
            Destination(output, Path.Combine(repo, "local"));
            using var doc = JsonDocument.Parse(ReadPinned(planPath, PlanSha)); var plan = doc.RootElement;
            Require(plan.GetProperty("schemaVersion").GetInt32() == 1, "Schema1");
            Require(HashFile(Path.Combine(game, "nightreign.exe")) == Text(plan, "nrExeSha256"), "Pinned installed executable");
            NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly, (name, _, _) => name.StartsWith("oo2core_", StringComparison.Ordinal) ? NativeLibrary.Load(Path.Combine(game, name)) : IntPtr.Zero);
            Directory.SetCurrentDirectory(game);
            var nativeBytes = ReadPinned(Text(plan, "nrControl"), Text(plan, "nrControlSha256"));
            var baseline = ReadPinned(Text(plan, "baselineMaleBody"), Text(plan, "baselineMaleBodySha256"));
            var materialBytes = ReadPinned(Text(plan, "nativeMaterials"), Text(plan, "nativeMaterialsSha256"));
            var commonBytes = ReadPinned(Text(plan, "sourceSharedTextures"), Text(plan, "sourceSharedTexturesSha256"));
            ReadPinned(Text(plan, "collisionPath"), Text(plan, "collisionSha256"));
            var materialBinder = BND4.Read(materialBytes); var originalMaterials = BND4.Read(materialBytes);
            Require(materialBinder.Files.Count == 17925 && materialBinder.Files.Count == plan.GetProperty("nativeMaterialEntryCount").GetInt32(), "Accepted native-plus29 material count");
            var common = TPF.Read(commonBytes); var textureAliases = plan.GetProperty("textureAliases").EnumerateArray().ToArray();
            Require(textureAliases.Length == 4, "Four actual sampled body-hair maps");
            var aliases = plan.GetProperty("materialAliases").EnumerateArray().ToArray(); Require(aliases.Length == 2, "Two material aliases only");
            var usedKeys = materialBinder.Files.Where(f => f.Bytes.Length >= 36 && f.Bytes.Span[..4].SequenceEqual("MAB\0"u8)).Select(f => BinaryPrimitives.ReadUInt32LittleEndian(f.Bytes.Span.Slice(32, 4))).ToHashSet();
            var pathMap = aliases.ToDictionary(a => Text(a, "nativeName"), a => Text(a, "aliasName"), StringComparer.OrdinalIgnoreCase);
            int nextId = materialBinder.Files.Max(f => f.ID) + 1; var addedMaterials = new List<object>();
            foreach (var a in aliases)
            {
                var original = materialBinder.Files.Single(f => Stem(f.Name).Equals(Text(a, "nativeName"), StringComparison.OrdinalIgnoreCase));
                Require(Hash(original.Bytes.Span) == Text(a, "nativePayloadSha256"), "Native prototype payload");
                var m = MATBIN.Read(original.Bytes); var before = MATBIN.Read(original.Bytes);
                Require(m.ShaderPath == Text(a, "shaderPath"), "Native shader family retained");
                var key = a.GetProperty("sourceErKey").GetUInt32(); Require(usedKeys.Add(key), "Unique original ER opaque key in current main binder");
                m.Key = key; m.SourcePath = Text(a, "aliasName") + ".matxml";
                foreach (var s in m.Samplers)
                {
                    string leaf = Stem(s.Path);
                    var t = textureAliases.Single(t => Text(t, "sourceName").Equals(leaf, StringComparison.OrdinalIgnoreCase));
                    s.Path = Text(t, "aliasName") + ".tif";
                }
                var encoded = m.Write(); var verify = MATBIN.Read(encoded);
                Equal(before.Params, verify.Params, "All native shader parameters/types/keys/values unchanged");
                Require(before.ShaderPath == verify.ShaderPath && before.Samplers.Count == verify.Samplers.Count, "Native shader/sampler shape");
                for (int i = 0; i < before.Samplers.Count; ++i)
                    Require(before.Samplers[i].Type == verify.Samplers[i].Type && before.Samplers[i].Key == verify.Samplers[i].Key && before.Samplers[i].Unk14 == verify.Samplers[i].Unk14, "Native sampler ABI retained");
                string name = original.Name[..(original.Name.LastIndexOf('\\') + 1)] + Text(a, "aliasName") + ".matbin";
                Require(!materialBinder.Files.Any(f => Stem(f.Name).Equals(Text(a, "aliasName"), StringComparison.OrdinalIgnoreCase)), "Unique alias filename");
                materialBinder.Files.Add(new BinderFile(original.Flags, nextId, name, encoded) { CompressionType = original.CompressionType });
                addedMaterials.Add(new { id = nextId++, name, sha256 = Hash(encoded), opaqueKey = key, shaderPath = m.ShaderPath });
            }
            var materialOutput = materialBinder.Write(); var mv = BND4.Read(materialOutput);
            HeaderEqual(originalMaterials, mv); Require(mv.Files.Count == 17927, "Only two definitions appended");
            for (int i = 0; i < originalMaterials.Files.Count; ++i) EntryEqual(originalMaterials.Files[i], mv.Files[i]);
            var sources = plan.GetProperty("sourceRecords").EnumerateArray().ToArray(); Require(sources.Length == 24, "Twelve high/low body pairs");
            var pending = new List<(string path, byte[] bytes)>(); var records = new List<object>();
            foreach (var record in sources)
            {
                string part = Text(record, "part"); bool low = record.GetProperty("lowDetail").GetBoolean(); string stem = low ? part[..^2] : part;
                var sourceBytes = ReadPinned(Text(record, "source"), Text(record, "sourceSha256")); var source = BND4.Read(sourceBytes);
                Require(source.Files.Count == 2 && source.Files.Any(f => f.ID == 100) && source.Files.Any(f => f.ID == 200), "Original complete two-entry body source");
                var sourceModelFile = source.Files.Single(f => f.ID == 200); Require(Hash(sourceModelFile.Bytes.Span) == Text(record, "sourceFlverSha256"), "Original source FLVER");
                var sourceModel = FLVER2.Read(sourceModelFile.Bytes); Require(sourceModel.Meshes.Count == record.GetProperty("sourceMeshCount").GetInt32(), "Source mesh shape");
                BND4 target; FLVER2 model; byte[][]? acceptedStreams = null; var fallbacks = new List<object>();
                if (stem == "fc_m_0000")
                {
                    target = BND4.Read(baseline); var acceptedFile = target.Files.Single(f => f.Name.EndsWith(".flver", StringComparison.OrdinalIgnoreCase));
                    model = FLVER2.Read(acceptedFile.Bytes); acceptedStreams = RawStreams(acceptedFile.Bytes.Span, model);
                }
                else
                {
                    target = BND4.Read(nativeBytes); model = FLVER2.Read(target.Files.Single(f => f.Name.EndsWith(".flver", StringComparison.OrdinalIgnoreCase)).Bytes);
                    model = RetargetBody(sourceModel, model, fallbacks);
                }
                Require(model.Nodes.Count == 245 && model.Meshes.Count == sourceModel.Meshes.Count, "Full source mesh count on accepted245-node rig");
                foreach (var material in model.Materials)
                    if (pathMap.TryGetValue(Stem(material.MTD), out var alias)) material.MTD = alias + ".matxml";
                var tpf = TPF.Read(source.Files.Single(f => f.ID == 100).Bytes);
                var originalTexturePins = tpf.Textures.Select(t => new { t.Name, sha256 = Hash(t.Bytes) }).ToArray();
                foreach (var t in textureAliases)
                {
                    var original = common.Textures.Single(x => x.Name == Text(t, "sourceName"));
                    Require(Hash(original.Bytes) == Text(t, "sha256") && original.Format == t.GetProperty("Format").GetByte(), "Original ER sampled texture bytes/format");
                    string name = Text(t, "aliasName") + (low ? "_l" : ""); Require(!tpf.Textures.Any(x => x.Name == name), "Local texture alias collision");
                    // Clone the complete original texture metadata through its parser.
                    var container = TPF.Read(commonBytes); var texture = container.Textures.Single(x => x.Name == Text(t, "sourceName")); texture.Name = name; tpf.Textures.Add(texture);
                }
                var outputFlver = model.Write(); var verified = FLVER2.Read(outputFlver);
                Verify(model, verified); Require(verified.Meshes.Count == sourceModel.Meshes.Count, "Original full geometry retained");
                if (acceptedStreams != null)
                {
                    var after = RawStreams(outputFlver, verified); Require(after.Length == acceptedStreams.Length, "Accepted M0 stream count");
                    for (int i = 0; i < after.Length; ++i) Require(after[i].AsSpan().SequenceEqual(acceptedStreams[i]), "Accepted M0 geometry bytes exact " + i);
                }
                var outputTpf = tpf.Write(); var tv = TPF.Read(outputTpf);
                Require(tv.Textures.Count == originalTexturePins.Length + 4, "Only four scoped texture aliases appended");
                foreach (var p in originalTexturePins) Require(tv.Textures.Single(t => t.Name == p.Name) is var v && Hash(v.Bytes) == p.sha256, "Every original body texture preserved");
                foreach (var t in textureAliases) Require(Hash(tv.Textures.Single(x => x.Name == Text(t, "aliasName") + (low ? "_l" : "")).Bytes) == Text(t, "sha256"), "Aliased ER pixels remain byte exact");
                var modelFile = target.Files.Single(f => f.Name.EndsWith(".flver", StringComparison.OrdinalIgnoreCase)); var textureFile = target.Files.Single(f => f.Name.EndsWith(".tpf", StringComparison.OrdinalIgnoreCase));
                modelFile.Bytes = outputFlver; textureFile.Bytes = outputTpf; target.Files.RemoveAll(f => f.ID != modelFile.ID && f.ID != textureFile.ID);
                foreach (var f in target.Files)
                {
                    string name = f.Name; foreach (string old in new[] { "bd_m_5000", "fc_m_0000" }) name = name.Replace(old, part, StringComparison.OrdinalIgnoreCase); f.Name = name;
                }
                var encodedBody = target.Write(); var bv = BND4.Read(encodedBody);
                Require(bv.Files.Count == 2 && bv.Files.Single(f => f.ID == modelFile.ID).Bytes.Span.SequenceEqual(outputFlver) && bv.Files.Single(f => f.ID == textureFile.ID).Bytes.Span.SequenceEqual(outputTpf), "Body nested payload round trip");
                string path = "parts/" + part + ".partsbnd.dcx"; pending.Add((path, encodedBody));
                records.Add(new { part, meshName = stem, bodyTypeNative = record.GetProperty("bodyTypeNative").GetInt32(), namingBodyTypeArgument = record.GetProperty("namingBodyTypeArgument").GetInt32(), musculature = record.GetProperty("musculature").GetInt32(), age = record.GetProperty("age").GetInt32(), lowDetail = low,
                    path, sha256 = Hash(encodedBody), flverSha256 = Hash(outputFlver), dataByteCount = BinaryPrimitives.ReadInt32LittleEndian(outputFlver.AsSpan(16, 4)), meshCount = verified.Meshes.Count, meshVertexCounts = verified.Meshes.Select(m => m.Vertices.Count), nodeCount = verified.Nodes.Count,
                    sourceBinderSha256 = Text(record, "sourceSha256"), sourceFlverSha256 = Text(record, "sourceFlverSha256"), acceptedM0GeometryBytesExact = acceptedStreams != null, fallbacks, originalBodyTexturesExact = true, bodyHairTextureAliases = 4 });
            }
            pending.Add(("material/allmaterial.matbinbnd.dcx", materialOutput));
            Destination(output, Path.Combine(repo, "local")); Directory.CreateDirectory(output);
            foreach (var p in pending) { string path = Path.Combine(output, p.path); Directory.CreateDirectory(Path.GetDirectoryName(path)!); using var f = new FileStream(path, FileMode.CreateNew); f.Write(p.bytes); }
            var manifest = new { kind = "scoped-original-creator-body-and-bodyhair-diagnostic", schemaVersion = 1, planSha256 = PlanSha, converterSha256 = HashFile(Path.Combine(repo, "tools/Chr.CreatorBodies/Program.cs")), checks,
                records, materials = new { sourceSha256 = Text(plan, "nativeMaterialsSha256"), outputSha256 = Hash(materialOutput), originalEntries = 17925, outputEntries = 17927, allOriginalEntriesAndHeaderPreserved = true, added = addedMaterials },
                textureAliases, globalCommonBodyUnchanged = true, sourceFilesUnchanged = true, inGameVerified = false,
                limitations = new[] { "Appearance-preview diagnostic; native mask/virtual material binding and all body variants need in-game verification", "Only the existing active245-node forearm fallback is used; source proxy meshes remain intact without invented materials", "Underlying virtual material setter and opaque material-key semantics are unproved", "High/low bodies retain actual original skin textures and use ER high-detail bodyhair payloads with corresponding local aliases", "Native heroes, world body integration and persistence are outside this artifact converter" } };
            using (var f = new FileStream(Path.Combine(output, "manifest.json"), FileMode.CreateNew)) JsonSerializer.Serialize(f, manifest, JsonOptions);
            Console.WriteLine($"Prepared24 scoped creator bodies and2 appended material definitions: {checks} checks; {output}"); return 0;
        }
        catch (Exception e) { Console.Error.WriteLine(e.Message); return 1; }
    }

    internal static FLVER2 RetargetBody(FLVER2 source, FLVER2 model, List<object> fallbacks)
    {
        var oldWorld = World(source.Nodes); int nativeMeshNode = model.Meshes[0].NodeIndex;
        model.Meshes.Clear(); model.Materials.Clear(); model.BufferLayouts.Clear(); model.GXLists.Clear(); model.Dummies.Clear();
        var mapping = new int[source.Nodes.Count]; var anchors = new int[source.Nodes.Count];
        for (int i = 0; i < source.Nodes.Count; ++i)
        {
            int ancestor = i, target = -1;
            while (ancestor >= 0) { target = model.Nodes.FindIndex(n => n.Name == source.Nodes[ancestor].Name && Active(n)); if (target >= 0) break; ancestor = source.Nodes[ancestor].ParentIndex; }
            anchors[i] = ancestor; mapping[i] = target;
        }
        var newWorld = World(model.Nodes); var transforms = oldWorld.Select((w, i) => { if (anchors[i] < 0) return Matrix4x4.Identity; Require(Matrix4x4.Invert(oldWorld[anchors[i]], out var inverse), "Invertible source anchor"); return inverse * newWorld[mapping[i]]; }).ToArray();
        foreach (var material in source.Materials) { material.MTD = Leaf(material.MTD); model.Materials.Add(material); }
        model.GXLists.AddRange(source.GXLists);
        foreach (var layout in source.BufferLayouts) { foreach (var m in layout) if (m.Semantic == FLVER.LayoutSemantic.BoneIndices) m.Type = FLVER.LayoutType.UByte4; model.BufferLayouts.Add(layout); }
        var usedFallbacks = new HashSet<string>();
        foreach (var mesh in source.Meshes)
        {
            var members = mesh.VertexBuffers.SelectMany(v => source.BufferLayouts[v.LayoutIndex]).Where(m => m.Semantic != FLVER.LayoutSemantic.Bitangent).GroupBy(m => (m.Semantic, index: m.Semantic is FLVER.LayoutSemantic.Position or FLVER.LayoutSemantic.Normal ? 0 : m.Index)).Select(g => g.First()).ToArray();
            mesh.VertexBuffers.Clear(); mesh.NodeIndex = nativeMeshNode;
            foreach (var m in members) { var type = m.Semantic == FLVER.LayoutSemantic.BoneIndices ? FLVER.LayoutType.UByte4 : m.Type; mesh.VertexBuffers.Add(new FLVER2.VertexBuffer(model.BufferLayouts.Count)); model.BufferLayouts.Add(new FLVER2.BufferLayout { new FLVER.LayoutMember(type, m.Semantic, m.Index) }); }
            int Resolve(int index) => mesh.BoneIndices.Count == 0 ? index : mesh.BoneIndices[index];
            foreach (var vertex in mesh.Vertices)
            {
                if (mesh.UseBoneWeights)
                {
                    Vector3 position = default, normal = default; var tangents = new Vector3[vertex.Tangents.Count]; float weight = 0;
                    for (int j = 0; j < 4; ++j)
                    {
                        float w = vertex.BoneWeights[j]; if (w <= 0) { vertex.BoneIndices[j] = 0; continue; } int bone = Resolve(vertex.BoneIndices[j]);
                        Require(bone >= 0 && bone < mapping.Length && mapping[bone] >= 0 && mapping[bone] <= 255, "Active native influence");
                        if (anchors[bone] != bone) { Require(source.Nodes[bone].Name == "L_ForeArmTwist1" && source.Nodes[anchors[bone]].Name == "L_Forearm", "Only accepted forearm fallback"); usedFallbacks.Add(source.Nodes[bone].Name); }
                        var transform = transforms[bone]; position += Vector3.Transform(vertex.Position, transform) * w; Require(Matrix4x4.Invert(transform, out var inverse), "Invertible bind transform");
                        normal += Vector3.TransformNormal(vertex.Normal, Matrix4x4.Transpose(inverse)) * w;
                        for (int t = 0; t < tangents.Length; ++t) tangents[t] += Vector3.TransformNormal(new Vector3(vertex.Tangents[t].X, vertex.Tangents[t].Y, vertex.Tangents[t].Z), transform) * w;
                        vertex.BoneIndices[j] = mapping[bone]; weight += w;
                    }
                    if (weight > 0) { vertex.Position = position / weight; vertex.Normal = Unit(normal); for (int t = 0; t < tangents.Length; ++t) vertex.Tangents[t] = new Vector4(Unit(tangents[t]), vertex.Tangents[t].W); }
                }
                else
                {
                    int bone = Resolve(vertex.NormalW); Require(bone >= 0 && bone < mapping.Length && mapping[bone] >= 0, "Active rigid influence"); Matrix4x4.Invert(newWorld[mapping[bone]], out var invTarget); var local = oldWorld[bone] * transforms[bone] * invTarget;
                    vertex.Position = Vector3.Transform(vertex.Position, local); Matrix4x4.Invert(local, out var invLocal); vertex.Normal = Unit(Vector3.TransformNormal(vertex.Normal, Matrix4x4.Transpose(invLocal)));
                    for (int t = 0; t < vertex.Tangents.Count; ++t) vertex.Tangents[t] = new Vector4(Unit(Vector3.TransformNormal(new Vector3(vertex.Tangents[t].X, vertex.Tangents[t].Y, vertex.Tangents[t].Z), local)), vertex.Tangents[t].W); vertex.NormalW = mapping[bone];
                }
            }
            mesh.BoneIndices.Clear(); if (mesh.BoundingBox != null) { mesh.BoundingBox.Min = new Vector3(-5); mesh.BoundingBox.Max = new Vector3(5); } model.Meshes.Add(mesh);
        }
        foreach (var n in model.Nodes) { n.BoundingBoxMin = new Vector3(-5); n.BoundingBoxMax = new Vector3(5); }
        model.Header.BoundingBoxMin = new Vector3(-5); model.Header.BoundingBoxMax = new Vector3(5);
        foreach (var name in usedFallbacks) fallbacks.Add(new { source = name, anchor = "L_Forearm" }); return model;
    }
    internal static void Verify(FLVER2 a, FLVER2 b)
    {
        Require(a.Nodes.Count == 245 && a.Meshes.Count == b.Meshes.Count, "Complete converted body shape"); Equal(a.Nodes, b.Nodes, "Native nodes preserved"); Equal(a.Skeletons, b.Skeletons, "Native skeleton maps preserved"); Equal(a.Materials, b.Materials, "Complete material references preserved"); Equal(a.GXLists, b.GXLists, "Complete GX lists preserved");
        for (int i = 0; i < a.Meshes.Count; ++i)
        {
            var x = a.Meshes[i]; var y = b.Meshes[i]; Equal(x.FaceSets, y.FaceSets, "Topology and flags preserved"); Require(x.Vertices.Count == y.Vertices.Count && x.UseBoneWeights == y.UseBoneWeights, "Vertex count/skinning mode preserved");
            foreach (var v in y.Vertices) { Require(float.IsFinite(v.Position.X) && float.IsFinite(v.Position.Y) && float.IsFinite(v.Position.Z) && v.Position.Length() <= 10, "Finite bounded converted positions"); for (int j = 0; y.UseBoneWeights && j < 4; ++j) if (v.BoneWeights[j] > 0) Require(v.BoneIndices[j] >= 0 && v.BoneIndices[j] < b.Nodes.Count && Active(b.Nodes[v.BoneIndices[j]]), "Converted active influence"); }
            for (int j = 0; j < x.Vertices.Count; ++j) { var v = x.Vertices[j]; var w = y.Vertices[j]; Require(v.Position == w.Position, "Converted position exact"); for (int k = 0; k < 4; ++k) Require(v.BoneWeights[k] == w.BoneWeights[k] && v.BoneIndices[k] == w.BoneIndices[k], "Converted weight/index exact"); }
        }
    }
    private static byte[][] RawStreams(ReadOnlySpan<byte> file, FLVER2 model)
    {
        int start = BinaryPrimitives.ReadInt32LittleEndian(file.Slice(12, 4)); var all = new List<byte[]>();
        foreach (var m in model.Meshes) foreach (var b in m.VertexBuffers) { int offset = Field(b, "BufferOffset"), size = checked(Field(b, "VertexSize") * Field(b, "VertexCount")); all.Add(file.Slice(start + offset, size).ToArray()); } return all.ToArray();
    }
    private static int Field(FLVER2.VertexBuffer b, string name) => (int)typeof(FLVER2.VertexBuffer).GetField(name, BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(b)!;
    private static Matrix4x4[] World(List<FLVER.Node> nodes)
    { var values = new Matrix4x4[nodes.Count]; var visited = new byte[nodes.Count]; Matrix4x4 Get(int i) { if (visited[i] == 2) return values[i]; Require(visited[i] != 1, "Acyclic source skeleton"); visited[i] = 1; values[i] = nodes[i].ComputeLocalTransform(); if (nodes[i].ParentIndex >= 0) values[i] *= Get(nodes[i].ParentIndex); visited[i] = 2; return values[i]; } for (int i = 0; i < nodes.Count; ++i) Get(i); return values; }
    private static Vector3 Unit(Vector3 v) => v.LengthSquared() > 1e-12f ? Vector3.Normalize(v) : v;
    private static bool Active(FLVER.Node n) => (n.Flags & FLVER.Node.NodeFlags.Bone) != 0 && (n.Flags & FLVER.Node.NodeFlags.Disabled) == 0;
    private static string Leaf(string p) => p.Replace('\\', '/').Split('/').Last(); private static string Stem(string p) => Path.GetFileNameWithoutExtension(Leaf(p));
    private static string Text(JsonElement j, string key) => j.GetProperty(key).GetString()!;
    private static void Equal<T>(T a, T b, string label) => Require(JsonSerializer.Serialize(a, JsonOptions) == JsonSerializer.Serialize(b, JsonOptions), label);
    private static void EntryEqual(BinderFile a, BinderFile b) => Require(a.ID == b.ID && a.Name == b.Name && a.Flags == b.Flags && a.CompressionType == b.CompressionType && a.Bytes.Span.SequenceEqual(b.Bytes.Span), "Existing material entry fully preserved");
    private static void HeaderEqual(BND4 a, BND4 b) => Require(a.Version == b.Version && a.Format == b.Format && a.Unk04 == b.Unk04 && a.Unk05 == b.Unk05 && a.BigEndian == b.BigEndian && a.BitBigEndian == b.BitBigEndian && a.Unicode == b.Unicode && a.Extended == b.Extended && a.Compression == b.Compression, "Existing material binder header preserved");
    private static string Repository() { for (var d = new DirectoryInfo(Directory.GetCurrentDirectory()); d != null; d = d.Parent) if (File.Exists(Path.Combine(d.FullName, "tools/Chr.Data/Chr.Data.csproj"))) return d.FullName; throw new IOException("Run from project workspace."); }
    private static void Destination(string p, string root) { Require(p.StartsWith(root + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase), "Fresh project-local output required"); NoReparse(p); Require(!Directory.Exists(p) && !File.Exists(p), "Output exists"); }
    private static void NoReparse(string p) { for (string? d = Path.GetFullPath(p); d != null; d = Path.GetDirectoryName(d)) if ((File.Exists(d) || Directory.Exists(d)) && (File.GetAttributes(d) & FileAttributes.ReparsePoint) != 0) throw new IOException("Reparse path refused"); }
    private static byte[] ReadPinned(string p, string sha) { NoReparse(p); var b = File.ReadAllBytes(p); Require(Hash(b) == sha, "Pinned input differs: " + p); return b; }
    private static string Hash(ReadOnlySpan<byte> b) => Convert.ToHexString(SHA256.HashData(b)).ToLowerInvariant(); private static string HashFile(string p) { NoReparse(p); using var f = File.OpenRead(p); return Convert.ToHexString(SHA256.HashData(f)).ToLowerInvariant(); }
    private static void Require(bool ok, string label) { ++checks; if (!ok) throw new InvalidDataException(label); }
}
