using System.Numerics;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.RegularExpressions;
using SoulsFormats;

// Converts one Elden Ring armor set (hd/bd/am/lg) into four independent Nightreign parts bound to the native Wylder rig,
// and registers four EquipParamProtector rows for them so the pieces can be equipped separately (ER-style mix and match).
// Material names (including the "#NN#" body-mask tags) are preserved so armor invisibility flags can target base-body meshes.
internal static class ArmorSet
{
    private static readonly (string Prefix, int Offset, string Label)[] Pieces =
        { ("hd", 0, "Head"), ("bd", 100, "Body"), ("am", 200, "Arms"), ("lg", 300, "Legs") };

    internal sealed record Spec(string Name, int ErModel, int ErRowBase, int NewModel, int NewRowBase);

    // armor-set <game> <ER-files> <NR-files> <NR-param-assets> <ER-rows.json> <input-package> <new-output>
    //           <erModelId> <erRowBase> <newModelId> <newRowBase> <name>
    public static int Run(string[] args) => Build(args, new[] { new Spec(args[12], int.Parse(args[8]), int.Parse(args[9]), int.Parse(args[10]), int.Parse(args[11])) }, "armor-set.json");

    // armor-sets <game> <ER-files> <NR-files> <NR-param-assets> <ER-rows.json> <input-package> <new-output> <sets.json>
    // sets.json: [{"name":"Bull-Goat","erModel":1180,"erRowBase":140000,"newModel":9210,"newRowBase":6210000}, ...]
    public static int RunMany(string[] args)
    {
        using var doc = JsonDocument.Parse(File.ReadAllText(Path.GetFullPath(args[8])));
        var specs = doc.RootElement.EnumerateArray().Select(e => new Spec(e.GetProperty("name").GetString()!, e.GetProperty("erModel").GetInt32(),
            e.GetProperty("erRowBase").GetInt32(), e.GetProperty("newModel").GetInt32(), e.GetProperty("newRowBase").GetInt32())).ToArray();
        if (specs.Length == 0 || specs.Select(x => x.NewModel).Distinct().Count() != specs.Length || specs.Select(x => x.NewRowBase).Distinct().Count() != specs.Length)
            throw new ArgumentException("Sets need unique new model and row IDs");
        return Build(args, specs, "armor-sets.json");
    }

    private static int Build(string[] args, Spec[] specs, string reportName)
    {
        var game = Path.GetFullPath(args[1]);
        var er = Path.GetFullPath(args[2]);
        var nr = Path.GetFullPath(args[3]);
        var assets = Path.GetFullPath(args[4]);
        var erRowsPath = Path.GetFullPath(args[5]);
        var package = Path.GetFullPath(args[6]);
        var output = Path.GetFullPath(args[7]);
        if (Directory.Exists(output) || output.StartsWith(game + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
            throw new IOException("Choose a new output directory outside the game.");
        NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly, (name, _, _) =>
            name.StartsWith("oo2core_", StringComparison.Ordinal) ? NativeLibrary.Load(Path.Combine(game, name)) : IntPtr.Zero);
        Directory.SetCurrentDirectory(game);
        var mod = Path.Combine(output, "mod");
        Directory.CreateDirectory(Path.Combine(mod, "parts"));

        var neededMaterials = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var reports = new List<object>();
        foreach (var spec in specs)
            foreach (var piece in Pieces)
            {
                var source = Path.Combine(er, $"parts/{piece.Prefix}_m_{spec.ErModel}.partsbnd.dcx");
                var name = $"{piece.Prefix}_m_{spec.NewModel}";
                var (bytes, report, materials) = ConvertPiece(source, Path.Combine(nr, "parts/bd_m_5000.partsbnd.dcx"), piece.Prefix, spec.NewModel);
                File.WriteAllBytes(Path.Combine(mod, $"parts/{name}.partsbnd.dcx"), bytes);
                File.WriteAllBytes(Path.Combine(mod, $"parts/{name}_l.partsbnd.dcx"), bytes);
                foreach (var material in materials) neededMaterials.Add(material);
                reports.Add(report);
            }

        // Materials: start from the package's current binder so earlier imports are preserved.
        var baseMaterials = Path.Combine(package, "mod/material/allmaterial.matbinbnd.dcx");
        var mats = BND4.Read(File.Exists(baseMaterials) ? baseMaterials : Path.Combine(nr, "material/allmaterial.matbinbnd.dcx"));
        var erMats = BND4.Read(Path.Combine(er, "material/allmaterial.matbinbnd.dcx"));
        int imported = 0;
        var missing = new List<string>();
        foreach (var name in neededMaterials)
        {
            if (mats.Files.Any(f => Path.GetFileName(f.Name).Equals(name, StringComparison.OrdinalIgnoreCase))) continue;
            var file = erMats.Files.FirstOrDefault(f => Path.GetFileName(f.Name).Equals(name, StringComparison.OrdinalIgnoreCase));
            if (file == null) { missing.Add(name); continue; }
            file.ID = mats.Files.Max(f => f.ID) + 1; mats.Files.Add(file); imported++;
        }
        if (imported > 0)
        {
            Directory.CreateDirectory(Path.Combine(mod, "material"));
            mats.Write(Path.Combine(mod, "material/allmaterial.matbinbnd.dcx"));
        }

        var regulation = AddRows(package, assets, erRowsPath, specs, mod);

        File.WriteAllText(Path.Combine(output, reportName), JsonSerializer.Serialize(new
        {
            sets = specs.Select(x => new { setName = x.Name, erModel = x.ErModel, erRowBase = x.ErRowBase, newModel = x.NewModel, newRowBase = x.NewRowBase }),
            // Single-set compatibility with earlier tooling.
            setName = specs[0].Name, erModel = specs[0].ErModel, erRowBase = specs[0].ErRowBase, newModel = specs[0].NewModel, newRowBase = specs[0].NewRowBase,
            materialsImported = imported, materialsMissing = missing,
            regulation, reports,
            files = Directory.GetFiles(mod, "*", SearchOption.AllDirectories).Select(p => new
            {
                path = Path.GetRelativePath(mod, p).Replace('\\', '/'),
                sha256 = Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(p))).ToLowerInvariant()
            })
        }, new JsonSerializerOptions { WriteIndented = true }));
        Console.WriteLine($"Built {specs.Length} armor set(s): {output} (materials imported {imported}, missing {missing.Count})");
        return missing.Count == 0 ? 0 : 2;
    }

    internal static (byte[] Bytes, object Report, HashSet<string> Materials) ConvertPiece(string erPath, string templatePath, string prefix, int newModel, char gender = 'm', bool keepCloth = false)
    {
        var target = BND4.Read(templatePath);
        var modelFile = target.Files.Single(f => f.Name.EndsWith(".flver"));
        var textureFile = target.Files.Single(f => f.Name.EndsWith(".tpf"));
        var model = FLVER2.Read(modelFile.Bytes);
        var nativeNames = model.Nodes.Select(n => n.Name).ToHashSet();
        var nativeMeshNode = model.Meshes[0].NodeIndex;
        model.Meshes.Clear(); model.Materials.Clear(); model.BufferLayouts.Clear(); model.GXLists.Clear(); model.Dummies.Clear();
        var textures = TPF.Read(textureFile.Bytes); textures.Textures.Clear();

        var part = BND4.Read(erPath);
        var source = FLVER2.Read(part.Files.Single(f => f.Name.EndsWith(".flver")).Bytes);
        var oldWorld = World(source.Nodes);
        var mapping = new int[source.Nodes.Count];
        var anchors = new int[source.Nodes.Count];
        var fallbacks = new List<object>();
        for (int i = 0; i < source.Nodes.Count; i++)
        {
            int ancestor = i, existing = -1;
            while (ancestor >= 0)
            {
                // Same rule as the body port: skip disabled placeholder nodes and use the nearest active native bone.
                existing = model.Nodes.FindIndex(n => n.Name == source.Nodes[ancestor].Name && IsSkinningBone(n));
                if (existing >= 0) break;
                ancestor = source.Nodes[ancestor].ParentIndex;
            }
            anchors[i] = ancestor;
            mapping[i] = existing;
            if (ancestor != i) fallbacks.Add(new { source = source.Nodes[i].Name, anchor = ancestor < 0 ? null : source.Nodes[ancestor].Name });
        }
        var newWorld = World(model.Nodes);
        // Free-floating armor/cloth helper bones (roots without a native counterpart or ancestor) are attached rigidly to the
        // nearest active native bone by bind position; geometry stays exactly where it is at the bind pose.
        var nearest = new bool[source.Nodes.Count];
        for (int i = 0; i < source.Nodes.Count; i++)
        {
            if (mapping[i] >= 0 || !IsSkinningBone(source.Nodes[i])) continue;
            int best = -1; float bestDistance = float.MaxValue;
            for (int n = 0; n < model.Nodes.Count; n++)
            {
                if (!IsSkinningBone(model.Nodes[n])) continue;
                var distance = Vector3.DistanceSquared(newWorld[n].Translation, oldWorld[i].Translation);
                if (distance < bestDistance) { bestDistance = distance; best = n; }
            }
            if (best < 0) continue;
            mapping[i] = best; anchors[i] = i; nearest[i] = true;
            fallbacks.Add(new { source = source.Nodes[i].Name, nearestNative = model.Nodes[best].Name, distance = MathF.Sqrt(bestDistance) });
        }
        var transforms = oldWorld.Select((w, i) =>
        {
            if (anchors[i] < 0 || nearest[i]) return Matrix4x4.Identity;
            if (!Matrix4x4.Invert(oldWorld[anchors[i]], out var inverse)) throw new InvalidDataException("Singular source bind pose.");
            return inverse * newWorld[mapping[i]];
        }).ToArray();

        // Cloth port: keep the Elden Ring bones that have no native counterpart as extra skeleton nodes (bound where they sit at the
        // bind pose), so the part's own Havok cloth data can drive them. Vertices stay skinned to these nodes instead of collapsing
        // onto the nearest native bone.
        var extraIndexOf = new Dictionary<int, int>();
        var clothNotes = new List<string>();
        if (keepCloth)
        {
            var extras = new List<int>();
            for (int i = 0; i < source.Nodes.Count; i++)
                if (!model.Nodes.Any(n => n.Name == source.Nodes[i].Name)) { extraIndexOf[i] = model.Nodes.Count + extras.Count; extras.Add(i); }
            int nativeCount = model.Nodes.Count;
            var extraWorld = new Dictionary<int, Matrix4x4>();
            foreach (var i in extras) extraWorld[i] = oldWorld[i] * transforms[i];
            foreach (var i in extras)
            {
                int sp = source.Nodes[i].ParentIndex, parent;
                Matrix4x4 parentWorld;
                if (sp >= 0 && extraIndexOf.TryGetValue(sp, out var pe)) { parent = pe; parentWorld = extraWorld[sp]; }
                else if (sp >= 0 && model.Nodes.FindIndex(0, nativeCount, n => n.Name == source.Nodes[sp].Name) is var pn && pn >= 0) { parent = pn; parentWorld = newWorld[pn]; }
                else
                {
                    // No native ancestor: hang it off the nearest native bone.
                    int best = -1; float bestDistance = float.MaxValue;
                    for (int n = 0; n < nativeCount; n++)
                    {
                        if (!IsSkinningBone(model.Nodes[n])) continue;
                        var distance = Vector3.DistanceSquared(newWorld[n].Translation, extraWorld[i].Translation);
                        if (distance < bestDistance) { bestDistance = distance; best = n; }
                    }
                    parent = best; parentWorld = best >= 0 ? newWorld[best] : Matrix4x4.Identity;
                }
                if (!Matrix4x4.Invert(parentWorld, out var parentInverse)) throw new InvalidDataException("Singular parent bind pose.");
                var local = extraWorld[i] * parentInverse;
                // Local matrix is S * Rx * Rz * Ry * T (row vectors): Rz's sine sits at [0][1], Ry's at [0][2], Rx's at [2][1].
                float sinZ = Math.Clamp(local.M12, -1f, 1f);
                var rotation = new Vector3(MathF.Atan2(-local.M32, local.M22), MathF.Atan2(-local.M13, local.M11), MathF.Asin(sinZ));
                var node = new FLVER.Node
                {
                    Name = source.Nodes[i].Name, ParentIndex = (short)parent, Translation = new Vector3(local.M41, local.M42, local.M43),
                    Rotation = rotation, Scale = source.Nodes[i].Scale, Flags = source.Nodes[i].Flags,
                    BoundingBoxMin = new Vector3(-5), BoundingBoxMax = new Vector3(5)
                };
                model.Nodes.Add(node);
            }
            // Link each new node into its parent's child chain (appended last), without disturbing the native ordering.
            for (int newIndex = model.Nodes.Count - extras.Count; newIndex < model.Nodes.Count; newIndex++)
            {
                int parent = model.Nodes[newIndex].ParentIndex;
                if (parent < 0) continue;
                var parentNode = model.Nodes[parent];
                if (parentNode.FirstChildIndex < 0) parentNode.FirstChildIndex = (short)newIndex;
                else
                {
                    int last = parentNode.FirstChildIndex, guard = 0;
                    while (model.Nodes[last].NextSiblingIndex >= 0 && guard++ < 4096) last = model.Nodes[last].NextSiblingIndex;
                    model.Nodes[last].NextSiblingIndex = (short)newIndex; model.Nodes[newIndex].PreviousSiblingIndex = (short)last;
                }
            }
            // Skinning bones whose name exists in the Nightreign part only as a disabled placeholder (the mantle and skirt anchors, for
            // example) are switched on and moved to where the Elden Ring cloth setup expects them.
            var revivedNative = new Dictionary<int, int>();
            for (int i = 0; i < source.Nodes.Count; i++)
            {
                if (extraIndexOf.ContainsKey(i) || !IsSkinningBone(source.Nodes[i])) continue;
                int native = model.Nodes.FindIndex(0, nativeCount, n => n.Name == source.Nodes[i].Name);
                if (native < 0 || IsSkinningBone(model.Nodes[native])) continue;
                revivedNative[native] = i;
                extraWorld[i] = oldWorld[i] * transforms[i];
            }
            foreach (var (native, i) in revivedNative.OrderBy(r => r.Key))
            {
                int parent = model.Nodes[native].ParentIndex;
                Matrix4x4 parentWorld = parent < 0 ? Matrix4x4.Identity : revivedNative.TryGetValue(parent, out var ps) ? extraWorld[ps] : newWorld[parent];
                if (!Matrix4x4.Invert(parentWorld, out var parentInverse)) throw new InvalidDataException("Singular parent bind pose.");
                var local = extraWorld[i] * parentInverse;
                float sinZ = Math.Clamp(local.M12, -1f, 1f);
                var node = model.Nodes[native];
                node.Translation = new Vector3(local.M41, local.M42, local.M43);
                node.Rotation = new Vector3(MathF.Atan2(-local.M32, local.M22), MathF.Atan2(-local.M13, local.M11), MathF.Asin(sinZ));
                node.Scale = source.Nodes[i].Scale;
                node.Flags = source.Nodes[i].Flags;
                mapping[i] = native;
            }
            clothNotes.Add($"revived {revivedNative.Count}");
            foreach (var pair in revivedNative) extraIndexOf[pair.Value] = pair.Key;
            for (int i = 0; i < source.Nodes.Count; i++)
                if (extraIndexOf.TryGetValue(i, out var created) && IsSkinningBone(source.Nodes[i])) mapping[i] = created;
            clothNotes.Add($"extra nodes {extras.Count}");
            newWorld = World(model.Nodes);
            // Self-check: the stored local transforms must rebuild exactly the world bind poses the vertices were moved to.
            float worst = 0; string worstName = "";
            foreach (var i in extras)
            {
                var rebuilt = newWorld[extraIndexOf[i]];
                var expected = extraWorld[i];
                var error = MathF.Abs(rebuilt.M41 - expected.M41) + MathF.Abs(rebuilt.M42 - expected.M42) + MathF.Abs(rebuilt.M43 - expected.M43);
                foreach (var (a, b) in new[] { (rebuilt.M11, expected.M11), (rebuilt.M12, expected.M12), (rebuilt.M13, expected.M13), (rebuilt.M21, expected.M21), (rebuilt.M22, expected.M22),
                    (rebuilt.M23, expected.M23), (rebuilt.M31, expected.M31), (rebuilt.M32, expected.M32), (rebuilt.M33, expected.M33) }) error += MathF.Abs(a - b);
                if (error > worst) { worst = error; worstName = source.Nodes[i].Name; }
            }
            foreach (var (native, i) in revivedNative)
            {
                var rebuilt = newWorld[native]; var expected = extraWorld[i];
                var error = MathF.Abs(rebuilt.M41 - expected.M41) + MathF.Abs(rebuilt.M42 - expected.M42) + MathF.Abs(rebuilt.M43 - expected.M43);
                if (error > worst) { worst = error; worstName = source.Nodes[i].Name + " (revived)"; }
            }
            Console.WriteLine($"    cloth bind check: {extras.Count} extra nodes + {revivedNative.Count} revived, worst error {worst:G4} at {worstName}");
            // How far the converter moved native bones relative to the Elden Ring part (0 = the two bind poses already agree).
            float moved = 0; int matched = 0; string movedName = "";
            for (int i = 0; i < source.Nodes.Count; i++)
            {
                if (extraIndexOf.ContainsKey(i)) continue;
                var native = model.Nodes.FindIndex(0, nativeCount, n => n.Name == source.Nodes[i].Name);
                if (native < 0) continue;
                matched++;
                var d = Vector3.Distance(oldWorld[i].Translation, newWorld[native].Translation);
                if (d > moved) { moved = d; movedName = source.Nodes[i].Name; }
            }
            Console.WriteLine($"    native bind poses: {matched} matched bones, largest ER-vs-NR bind distance {moved:G4} at {movedName}");
            var distances = new List<(float D, string Name, bool Skin)>();
            for (int i = 0; i < source.Nodes.Count; i++)
            {
                if (extraIndexOf.ContainsKey(i)) continue;
                var native = model.Nodes.FindIndex(0, nativeCount, n => n.Name == source.Nodes[i].Name);
                if (native < 0) continue;
                distances.Add((Vector3.Distance(oldWorld[i].Translation, newWorld[native].Translation), source.Nodes[i].Name, IsSkinningBone(source.Nodes[i])));
            }
            distances.Sort((a, b) => b.D.CompareTo(a.D));
            Console.WriteLine($"    bones moving more than 0.01: {distances.Count(d => d.D > 0.01f)} of {distances.Count}; more than 0.1: {distances.Count(d => d.D > 0.1f)}");
            var skinning = distances.Where(d => d.Skin).ToList();
            Console.WriteLine($"    skinning bones: {skinning.Count}; moving more than 0.001: {skinning.Count(d => d.D > 0.001f)}; more than 0.05: {skinning.Count(d => d.D > 0.05f)}");
            foreach (var d in skinning.Take(12)) Console.WriteLine($"      {d.D:G4}  {d.Name}");
        }

        int matOffset = model.Materials.Count, gxOffset = model.GXLists.Count;
        foreach (var material in source.Materials)
        {
            material.MTD = Path.GetFileName(material.MTD);
            if (material.GXIndex >= 0) material.GXIndex += gxOffset;
            model.Materials.Add(material); // name (and its #NN# mask tag) is preserved on purpose
        }
        model.GXLists.AddRange(source.GXLists);

        int influenced = 0;
        foreach (var mesh in source.Meshes)
        {
            var sourceMembers = mesh.VertexBuffers.SelectMany(v => source.BufferLayouts[v.LayoutIndex]).ToArray();
            mesh.MaterialIndex += matOffset;
            mesh.NodeIndex = nativeMeshNode;
            var members = sourceMembers.Where(m => m.Semantic != FLVER.LayoutSemantic.Bitangent)
                .GroupBy(m => (m.Semantic, index: m.Semantic is FLVER.LayoutSemantic.Position or FLVER.LayoutSemantic.Normal ? 0 : m.Index))
                .Select(g => g.First()).ToArray();
            mesh.VertexBuffers.Clear();
            foreach (var member in members)
            {
                var type = member.Semantic == FLVER.LayoutSemantic.BoneIndices ? FLVER.LayoutType.UByte4 : member.Type;
                var layout = new FLVER2.BufferLayout { new FLVER.LayoutMember(type, member.Semantic, member.Index) };
                mesh.VertexBuffers.Add(new FLVER2.VertexBuffer(model.BufferLayouts.Count));
                model.BufferLayouts.Add(layout);
            }
            int Resolve(int index) => mesh.BoneIndices.Count == 0 ? index : mesh.BoneIndices[index];
            foreach (var vertex in mesh.Vertices)
            {
                if (mesh.UseBoneWeights)
                {
                    Vector3 position = default, normal = default;
                    var tangents = new Vector3[vertex.Tangents.Count];
                    float weight = 0;
                    for (int j = 0; j < 4; j++)
                    {
                        var w = vertex.BoneWeights[j];
                        if (w <= 0) { vertex.BoneIndices[j] = 0; continue; }
                        var bone = Resolve(vertex.BoneIndices[j]);
                        if (bone < 0 || bone >= mapping.Length) throw new InvalidDataException("Bad source bone index.");
                        if (mapping[bone] < 0 || (!keepCloth && mapping[bone] > 255))
                        {
                            var chain = new List<string>(); for (int c = bone; c >= 0 && chain.Count < 12; c = source.Nodes[c].ParentIndex) chain.Add(source.Nodes[c].Name);
                            var native = model.Nodes.Where(n => n.Name == source.Nodes[bone].Name).Select(n => $"{n.Name}[flags={n.Flags},parent={n.ParentIndex}]");
                            throw new InvalidDataException($"No usable native binding for {source.Nodes[bone].Name} in {prefix}_m_{newModel} (source {Path.GetFileName(erPath)}); source chain {string.Join(" > ", chain)}; native {string.Join(",", native)}.");
                        }
                        var transform = transforms[bone];
                        position += Vector3.Transform(vertex.Position, transform) * w;
                        Matrix4x4.Invert(transform, out var inverse);
                        normal += Vector3.TransformNormal(vertex.Normal, Matrix4x4.Transpose(inverse)) * w;
                        for (int t = 0; t < tangents.Length; t++)
                            tangents[t] += Vector3.TransformNormal(new Vector3(vertex.Tangents[t].X, vertex.Tangents[t].Y, vertex.Tangents[t].Z), transform) * w;
                        vertex.BoneIndices[j] = mapping[bone]; weight += w; influenced++;
                    }
                    if (weight > 0)
                    {
                        vertex.Position = position / weight;
                        vertex.Normal = Unit(normal);
                        for (int t = 0; t < tangents.Length; t++) vertex.Tangents[t] = new Vector4(Unit(tangents[t]), vertex.Tangents[t].W);
                    }
                }
                else
                {
                    var bone = Resolve(vertex.NormalW);
                    if (mapping[bone] < 0) throw new InvalidDataException("No native static-mesh binding.");
                    Matrix4x4.Invert(newWorld[mapping[bone]], out var inverseTarget);
                    var local = oldWorld[bone] * transforms[bone] * inverseTarget;
                    vertex.Position = Vector3.Transform(vertex.Position, local);
                    Matrix4x4.Invert(local, out var inverseLocal);
                    vertex.Normal = Unit(Vector3.TransformNormal(vertex.Normal, Matrix4x4.Transpose(inverseLocal)));
                    for (int t = 0; t < vertex.Tangents.Count; t++)
                    {
                        var tangent = vertex.Tangents[t];
                        vertex.Tangents[t] = new Vector4(Unit(Vector3.TransformNormal(new Vector3(tangent.X, tangent.Y, tangent.Z), local)), tangent.W);
                    }
                    vertex.NormalW = mapping[bone];
                }
            }
            mesh.BoneIndices.Clear();
            if (keepCloth && mesh.UseBoneWeights)
            {
                // More than 256 skeleton nodes: weighted meshes index a per-mesh bone table instead of the node list.
                var table = new List<int>();
                foreach (var vertex in mesh.Vertices)
                    for (int j = 0; j < 4; j++)
                        if (vertex.BoneWeights[j] > 0 && !table.Contains(vertex.BoneIndices[j])) table.Add(vertex.BoneIndices[j]);
                if (table.Count == 0) table.Add(0);
                if (table.Count > 256) throw new InvalidDataException("A mesh uses more than 256 bones.");
                foreach (var vertex in mesh.Vertices)
                    for (int j = 0; j < 4; j++)
                        vertex.BoneIndices[j] = vertex.BoneWeights[j] > 0 ? table.IndexOf(vertex.BoneIndices[j]) : 0;
                mesh.BoneIndices.AddRange(table);
            }
            if (mesh.BoundingBox != null) { mesh.BoundingBox.Min = new Vector3(-5); mesh.BoundingBox.Max = new Vector3(5); }
            model.Meshes.Add(mesh);
        }
        foreach (var tpfFile in part.Files.Where(f => f.Name.EndsWith(".tpf")))
            foreach (var texture in TPF.Read(tpfFile.Bytes).Textures)
                if (!textures.Textures.Any(t => t.Name == texture.Name)) textures.Textures.Add(texture);

        var clothFiles = keepCloth ? target.Files.Where(f => f.Name.EndsWith("_c.hkx") || f.Name.EndsWith("_c.clm2") || f.Name.EndsWith(".anibnd")).ToList() : new List<BinderFile>();
        target.Files.RemoveAll(f => f.ID != modelFile.ID && f.ID != textureFile.ID && !clothFiles.Contains(f));
        if (keepCloth)
        {
            // Replace the template's cloth data with the Elden Ring part's own (same Havok 2018.1 tag format).
            var erHkx = part.Files.FirstOrDefault(f => f.Name.EndsWith("_c.hkx"));
            var erClm = part.Files.FirstOrDefault(f => f.Name.EndsWith("_c.clm2"));
            if (erHkx == null || erClm == null) throw new InvalidDataException("Source part has no cloth data.");
            clothFiles.Single(f => f.Name.EndsWith("_c.hkx")).Bytes = erHkx.Bytes;
            clothFiles.Single(f => f.Name.EndsWith("_c.clm2")).Bytes = erClm.Bytes;
        }
        if (keepCloth)
        {
            // The part's own skeleton (id 400) lists the bones the cloth simulation drives; rebuild it for this node list.
            var skeletonBinder = clothFiles.Single(f => f.Name.EndsWith(".anibnd"));
            var inner = BND4.Read(skeletonBinder.Bytes);
            var skeletonFile = inner.Files.Single(f => f.Name.EndsWith("Skeleton.hkx", StringComparison.OrdinalIgnoreCase));
            var templateHkx = skeletonFile.Bytes.ToArray();
            var built = PartSkeleton.Build(model, PartSkeleton.Read(templateHkx));
            var listed = built.Names.ToHashSet();
            var unlisted = model.Nodes.Where(n => IsSkinningBone(n) && !listed.Contains(n.Name)).Select(n => n.Name).ToList();
            if (unlisted.Count > 0) throw new InvalidDataException("Skinning bones missing from the part skeleton: " + string.Join(", ", unlisted.Take(5)));
            skeletonFile.Bytes = built.Write(templateHkx);
            skeletonBinder.Bytes = inner.Write();
            Console.WriteLine($"    part skeleton: {built.Names.Count} bones (template {PartSkeleton.Read(templateHkx).Names.Count})");
        }
        foreach (var n in model.Nodes) { n.BoundingBoxMin = new Vector3(-5); n.BoundingBoxMax = new Vector3(5); }
        model.Header.BoundingBoxMin = new Vector3(-5); model.Header.BoundingBoxMax = new Vector3(5);
        if (model.Header.Unk68 == 5) throw new NotSupportedException("This SoulsFormats GX writer does not support the variant-5 length convention.");
        modelFile.Bytes = model.Write();
        var roundtrip = FLVER2.Read(modelFile.Bytes);
        if (roundtrip.Meshes.Count != model.Meshes.Count || roundtrip.Nodes.Count != model.Nodes.Count)
            throw new InvalidDataException("Converted model failed round-trip verification.");
        foreach (var mesh in roundtrip.Meshes)
            foreach (var v in mesh.Vertices)
            {
                if (!float.IsFinite(v.Position.X) || !float.IsFinite(v.Position.Y) || !float.IsFinite(v.Position.Z) || v.Position.Length() > 10)
                    throw new InvalidDataException("Converted vertex is non-finite or outside the 10 m envelope.");
                for (int i = 0; mesh.UseBoneWeights && i < 4; i++)
                {
                    if (v.BoneWeights[i] <= 0) continue;
                    int node = mesh.BoneIndices.Count > 0 ? (v.BoneIndices[i] < mesh.BoneIndices.Count ? mesh.BoneIndices[v.BoneIndices[i]] : -1) : v.BoneIndices[i];
                    if (node < 0 || node >= roundtrip.Nodes.Count || !IsSkinningBone(roundtrip.Nodes[node]))
                        throw new InvalidDataException("Converted influence does not reference an active native skinning bone.");
                }
                if (!mesh.UseBoneWeights && (v.NormalW < 0 || v.NormalW >= roundtrip.Nodes.Count || !IsSkinningBone(roundtrip.Nodes[v.NormalW])))
                    throw new InvalidDataException("Converted rigid vertex does not reference an active native skinning bone.");
            }
        textureFile.Bytes = textures.Write();
        var nameFrom = new Regex("BD_M_5000", RegexOptions.IgnoreCase);
        foreach (var file in target.Files) file.Name = nameFrom.Replace(file.Name, $"{prefix.ToUpperInvariant()}_{char.ToUpperInvariant(gender)}_{newModel}");
        var bytes = target.Write().ToArray();
        var needed = model.Materials.Select(m => Path.GetFileNameWithoutExtension(m.MTD) + ".matbin").ToHashSet(StringComparer.OrdinalIgnoreCase);
        var report = new
        {
            part = $"{prefix}_{gender}_{newModel}", sourceNodes = source.Nodes.Count,
            matchedNative = source.Nodes.Count(n => nativeNames.Contains(n.Name)), rigidFallbacks = fallbacks.Count,
            meshes = source.Meshes.Count, weightedInfluences = influenced, textures = textures.Textures.Count,
            materialNames = model.Materials.Select(m => m.Name).ToArray()
        };
        return (bytes, report, needed);
    }

    private static object AddRows(string package, string assets, string erRowsPath, Spec[] specs, string mod)
    {
        var regulationPath = Path.Combine(package, "mod/regulation.bin");
        var source = File.ReadAllBytes(regulationPath);
        var binder = SFUtil.DecryptNightreignRegulation(source);
        var originals = binder.Files.ToDictionary(f => f.Name, f => f.Bytes.ToArray());
        var equipmentFile = binder.Files.Single(f => Path.GetFileName(f.Name.Replace('\\', '/')) == "EquipParamProtector.param");
        var equipment = PARAM.Read(equipmentFile.Bytes);
        var def = PARAMDEF.XmlDeserialize(Path.Combine(assets, "Defs/EquipParamProtector.xml"), true)
            .GetFilteredParamdefForRegulationVersion(ulong.Parse(binder.Version));
        Require(equipment.ApplyParamdefCarefully(def), "Exact armor schema");
        Require(equipment.Write().AsSpan().SequenceEqual(equipmentFile.Bytes.Span), "Armor baseline round trip");
        using var erDoc = JsonDocument.Parse(File.ReadAllText(erRowsPath));
        var erRows = erDoc.RootElement.GetProperty("rows").EnumerateArray().ToDictionary(r => r.GetProperty("id").GetInt32());
        var categories = new[] { 5, 2, 1, 6 };
        var copied = new List<object>();
        foreach (var spec in specs)
        {
            Require(equipment.Rows.All(r => Convert.ToInt32(r["equipModelId"].Value) != spec.NewModel), "Unused model ID " + spec.NewModel);
            for (int i = 0; i < 4; i++)
            {
                int id = spec.NewRowBase + Pieces[i].Offset;
                Require(equipment[id] == null, "Unused row ID " + id);
                var erRow = erRows[spec.ErRowBase + Pieces[i].Offset].GetProperty("fields");
                var row = new PARAM.Row(equipment[5000000 + Pieces[i].Offset]) { ID = id, Name = $"[Custom] {spec.Name} ({Pieces[i].Label})" };
                foreach (var cell in row.Cells) if (cell.Value is byte[] data) cell.Value = data.ToArray();
                row["equipModelId"].Value = Convert.ChangeType(spec.NewModel, row["equipModelId"].Value.GetType());
                // The Wylder template carries hero effects; custom armor must not.
                foreach (var key in new[] { "residentSpEffectId", "residentSpEffectId2", "residentSpEffectId3" })
                    row[key].Value = Convert.ChangeType(-1, row[key].Value.GetType());
                int fields = 0;
                foreach (var cell in row.Cells)
                {
                    var key = cell.Def.InternalName;
                    bool copy = key is "equipModelCategory" or "equipModelGender" or "headEquip" or "bodyEquip" or "armEquip" or "legEquip"
                        or "useFaceScale" or "simpleModelForDlc" || key.StartsWith("faceScale") || key.StartsWith("invisibleFlag");
                    if (!copy || !erRow.TryGetProperty(key, out var value) || value.ValueKind != JsonValueKind.Number) continue;
                    cell.Value = cell.Value switch
                    {
                        float => value.GetSingle(),
                        _ => Convert.ChangeType(value.GetInt64(), cell.Value.GetType())
                    };
                    fields++;
                }
                Require(Convert.ToInt32(row["equipModelCategory"].Value) == categories[i], "Piece category for " + Pieces[i].Label);
                equipment.Rows.Add(row);
                copied.Add(new { set = spec.Name, id, name = row.Name, copiedFields = fields });
            }
        }
        equipment.Rows.Sort((a, b) => a.ID.CompareTo(b.ID));
        equipmentFile.Bytes = equipment.Write();
        var encoded = SFUtil.EncryptNightreignRegulation(binder);
        var check = SFUtil.DecryptNightreignRegulation(encoded);
        foreach (var file in check.Files)
            if (file.Name != equipmentFile.Name) Require(file.Bytes.Span.SequenceEqual(originals[file.Name]), "Unchanged table " + Path.GetFileName(file.Name));
        var verified = PARAM.Read(check.Files.Single(f => f.Name == equipmentFile.Name).Bytes);
        Require(verified.ApplyParamdefCarefully(def), "Verified armor schema");
        var before = PARAM.Read(originals[equipmentFile.Name]); before.ApplyParamdefCarefully(def);
        Require(verified.Rows.Count == before.Rows.Count + 4 * specs.Length, "Expected row count");
        foreach (var row in before.Rows)
            Require(verified[row.ID] != null && row.Cells.All(c => JsonSerializer.Serialize(c.Value) == JsonSerializer.Serialize(verified[row.ID][c.Def.InternalName].Value)), "Unchanged row " + row.ID);
        File.WriteAllBytes(Path.Combine(mod, "regulation.bin"), encoded);
        return new { sourceSha256 = Hash(source), outputSha256 = Hash(encoded), rows = copied };
    }

    internal static string Hash(byte[] data) => Convert.ToHexString(SHA256.HashData(data)).ToLowerInvariant();
    internal static void Require(bool condition, string label) { if (!condition) throw new InvalidDataException(label); }
    private static Vector3 Unit(Vector3 v) => v.LengthSquared() > 1e-12f ? Vector3.Normalize(v) : v;
    private static bool IsSkinningBone(FLVER.Node node) =>
        (node.Flags & FLVER.Node.NodeFlags.Bone) != 0 && (node.Flags & FLVER.Node.NodeFlags.Disabled) == 0;

    private static Matrix4x4[] World(List<FLVER.Node> nodes)
    {
        var matrices = new Matrix4x4[nodes.Count]; var visited = new byte[nodes.Count];
        Matrix4x4 Get(int i)
        {
            if (visited[i] == 2) return matrices[i];
            if (visited[i] == 1) throw new InvalidDataException("Cyclic skeleton hierarchy.");
            visited[i] = 1;
            matrices[i] = nodes[i].ComputeLocalTransform();
            if (nodes[i].ParentIndex >= 0) matrices[i] *= Get(nodes[i].ParentIndex);
            visited[i] = 2; return matrices[i];
        }
        for (int i = 0; i < nodes.Count; i++) Get(i);
        return matrices;
    }
}
