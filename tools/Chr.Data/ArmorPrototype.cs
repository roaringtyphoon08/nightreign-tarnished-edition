using System.Numerics;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using SoulsFormats;

// A deliberately small runtime probe: one ER Knight set on Wylder's body slot.
// It retains the native animation/behavior skeleton and remaps cosmetic geometry.
internal static class ArmorPrototype
{
    public static int Run(string[] args)
    {
        var game = Path.GetFullPath(args[1]);
        var er = Path.GetFullPath(args[2]);
        var nr = Path.GetFullPath(args[3]);
        var output = Path.GetFullPath(args[4]);
        bool tarnished = args.Length == 6 && args[5] == "--tarnished-body";
        bool baseBody = args.Length == 6 && args[5] == "--tarnished-base-body";
        if (args.Length == 6 && !tarnished && !baseBody) throw new ArgumentException("Unknown geometry probe option");
        string modelId = tarnished ? "9100" : "5000";
        string outputPart = baseBody ? "fc_m_0000" : $"bd_m_{modelId}";
        if (Directory.Exists(output) || output.StartsWith(game, StringComparison.OrdinalIgnoreCase))
            throw new IOException("Choose a new output directory outside the game.");
        NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly, (name, _, _) =>
            name.StartsWith("oo2core_", StringComparison.Ordinal) ? NativeLibrary.Load(Path.Combine(game, name)) : IntPtr.Zero);
        Directory.SetCurrentDirectory(game);
        var target = BND4.Read(Path.Combine(nr, "parts/bd_m_5000.partsbnd.dcx"));
        var modelFile = target.Files.Single(f => f.Name.EndsWith(".flver"));
        var textureFile = target.Files.Single(f => f.Name.EndsWith(".tpf"));
        var model = FLVER2.Read(modelFile.Bytes);
        var sourceHeader = model.Header.Version;
        var sourceUnk68 = model.Header.Unk68;
        var nativeNames = model.Nodes.Select(n => n.Name).ToHashSet();
        var nativeMeshNode = model.Meshes[0].NodeIndex;
        model.Meshes.Clear(); model.Materials.Clear(); model.BufferLayouts.Clear(); model.GXLists.Clear();
        model.Dummies.Clear();
        var textures = TPF.Read(textureFile.Bytes); textures.Textures.Clear();
        var reports = new List<object>();
        var inputs = baseBody ? new[] { "fc_m_0000" } : tarnished ? new[] { "fc_m_0000", "lg_m_0000", "hd_m_1570" }
            : new[] { "hd_m_1570", "bd_m_1570", "am_m_1570", "lg_m_1570" };
        foreach (var partName in inputs)
        {
            var part = BND4.Read(Path.Combine(er, $"parts/{partName}.partsbnd.dcx"));
            var source = FLVER2.Read(part.Files.Single(f => f.Name.EndsWith(".flver")).Bytes);
            if (tarnished && partName == "fc_m_0000")
                source.Meshes.RemoveAll(m => !Enumerable.Range(3, 14).Any(i => source.Materials[m.MaterialIndex].Name == $"#{i:00}#"));
            var oldWorld = World(source.Nodes);
            var mapping = new int[source.Nodes.Count];
            var anchors = new int[source.Nodes.Count];
            var fallbacks = new List<object>();
            for (int i = 0; i < source.Nodes.Count; i++)
            {
                int ancestor = i, existing = -1;
                while (ancestor >= 0)
                {
                    // Name equality is insufficient: NR preserves disabled
                    // placeholder nodes in its all-skeleton map. In Wylder's
                    // body L_ForeArmTwist1 is such a node (213, Flags=Disabled,
                    // ParentIndex=-1), unlike the active ER bone of that name.
                    // Binding geometry to it produces an invalid skinning
                    // target. Fall back through the source hierarchy to the
                    // nearest actual native bone instead.
                    existing = model.Nodes.FindIndex(n => n.Name == source.Nodes[ancestor].Name && IsSkinningBone(n));
                    if (existing >= 0) break;
                    ancestor = source.Nodes[ancestor].ParentIndex;
                }
                // Non-bone mesh nodes need not exist in the target animation rig.
                // Weighted influences with no native ancestor are rejected below.
                anchors[i] = ancestor;
                mapping[i] = existing;
                if (ancestor != i) fallbacks.Add(new { source = source.Nodes[i].Name,
                    anchor = ancestor < 0 ? null : source.Nodes[ancestor].Name });
            }
            var newWorld = World(model.Nodes);
            var transforms = oldWorld.Select((w, i) => {
                if (anchors[i] < 0) return Matrix4x4.Identity;
                // Rigid cloth is attached to a native ancestor without collapsing
                // its offset onto that bone's origin. No unanimated bones remain
                // in vertex influences or exceed the native byte-index palette.
                if (!Matrix4x4.Invert(oldWorld[anchors[i]], out var inverse)) throw new InvalidDataException("Singular source bind pose.");
                return inverse * newWorld[mapping[i]];
            }).ToArray();
            int matOffset = model.Materials.Count, gxOffset = model.GXLists.Count, layoutOffset = model.BufferLayouts.Count;
            foreach (var material in source.Materials)
            {
                material.MTD = Path.GetFileName(material.MTD);
                if (material.GXIndex >= 0) material.GXIndex += gxOffset;
                model.Materials.Add(material);
            }
            model.GXLists.AddRange(source.GXLists);
            foreach (var layout in source.BufferLayouts)
            {
                foreach (var member in layout)
                    if (member.Semantic == FLVER.LayoutSemantic.BoneIndices)
                        member.Type = FLVER.LayoutType.UByte4;
                model.BufferLayouts.Add(layout);
            }
            int influenced = 0;
            foreach (var mesh in source.Meshes)
            {
                var sourceMembers = mesh.VertexBuffers.SelectMany(v => source.BufferLayouts[v.LayoutIndex]).ToArray();
                mesh.MaterialIndex += matOffset;
                mesh.NodeIndex = nativeMeshNode;
                if (!tarnished && !baseBody) foreach (var vb in mesh.VertexBuffers) vb.LayoutIndex += layoutOffset;
                else
                {
                    // Planar streams, matching NR storage. Drop duplicate cloth
                    // position/normal semantics; physics is intentionally rigid.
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
                    // FC assembly retains the original body/hair visibility masks.
                    if (tarnished)
                        model.Materials[mesh.MaterialIndex].Name = "Tarnished_" + model.Materials[mesh.MaterialIndex].Name.Replace("#", "");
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
                            if (mapping[bone] < 0 || mapping[bone] > 255) throw new InvalidDataException($"No usable native binding for {source.Nodes[bone].Name}.");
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
                if (mesh.BoundingBox != null)
                {
                    mesh.BoundingBox.Min = new Vector3(-5); mesh.BoundingBox.Max = new Vector3(5);
                }
                model.Meshes.Add(mesh);
            }
            foreach (var tpfFile in part.Files.Where(f => f.Name.EndsWith(".tpf")))
                foreach (var texture in TPF.Read(tpfFile.Bytes).Textures)
                    if (!textures.Textures.Any(t => t.Name == texture.Name)) textures.Textures.Add(texture);
            reports.Add(new { part = partName, sourceNodes = source.Nodes.Count,
                matchedNative = source.Nodes.Count(n => nativeNames.Contains(n.Name)), rigidFallbacks = fallbacks,
                meshes = source.Meshes.Count, weightedInfluences = influenced });
        }
        // Cloth simulation is deliberately excluded from this first geometry
        // probe. Its original bind bones remain, producing rigid cloth sections.
        target.Files.RemoveAll(f => f.ID != modelFile.ID && f.ID != textureFile.ID && (baseBody || !f.Name.EndsWith(".anibnd")));
        if (baseBody)
            foreach (var file in target.Files) file.Name = file.Name.Replace("bd_m_5000", outputPart, StringComparison.OrdinalIgnoreCase);
        foreach (var n in model.Nodes)
        {
            n.BoundingBoxMin = new Vector3(-5); n.BoundingBoxMax = new Vector3(5);
        }
        model.Header.BoundingBoxMin = new Vector3(-5); model.Header.BoundingBoxMax = new Vector3(5);
        if (model.Header.Unk68 == 5)
            throw new NotSupportedException("This SoulsFormats GX writer does not support the variant-5 length convention.");
        modelFile.Bytes = model.Write();
        var roundtrip = FLVER2.Read(modelFile.Bytes);
        if (roundtrip.Meshes.Count != model.Meshes.Count || roundtrip.Nodes.Count != model.Nodes.Count)
            throw new InvalidDataException("Converted model failed round-trip verification.");
        foreach (var mesh in roundtrip.Meshes)
            foreach (var v in mesh.Vertices)
            {
                if (!float.IsFinite(v.Position.X) || !float.IsFinite(v.Position.Y) || !float.IsFinite(v.Position.Z)
                    || v.Position.Length() > 10)
                    throw new InvalidDataException("Converted vertex is non-finite or outside the probe's 10 m envelope.");
                for (int i = 0; mesh.UseBoneWeights && i < 4; i++)
                    if (v.BoneWeights[i] > 0 && (v.BoneIndices[i] < 0 || v.BoneIndices[i] >= roundtrip.Nodes.Count
                        || !IsSkinningBone(roundtrip.Nodes[v.BoneIndices[i]])))
                        throw new InvalidDataException("Converted influence does not reference an active native skinning bone.");
                if (!mesh.UseBoneWeights && (v.NormalW < 0 || v.NormalW >= roundtrip.Nodes.Count
                    || !IsSkinningBone(roundtrip.Nodes[v.NormalW])))
                    throw new InvalidDataException("Converted rigid vertex does not reference an active native skinning bone.");
            }
        textureFile.Bytes = textures.Write();
        if (tarnished)
            foreach (var file in target.Files) file.Name = file.Name.Replace("5000", modelId);
        var mod = Path.Combine(output, "mod");
        Directory.CreateDirectory(Path.Combine(mod, "parts"));
        target.Write(Path.Combine(mod, $"parts/{outputPart}.partsbnd.dcx"));
        // Use the same probe geometry for the low-detail model to avoid an
        // apparent reversion to Wylder when the camera distance changes.
        target.Write(Path.Combine(mod, $"parts/{outputPart}_l.partsbnd.dcx"));
        var needed = model.Materials.Select(m => Path.GetFileNameWithoutExtension(m.MTD) + ".matbin").ToHashSet(StringComparer.OrdinalIgnoreCase);
        var mats = BND4.Read(Path.Combine(nr, "material/allmaterial.matbinbnd.dcx"));
        var erMats = BND4.Read(Path.Combine(er, "material/allmaterial.matbinbnd.dcx"));
        int imported = 0;
        foreach (var name in needed)
        {
            if (mats.Files.Any(f => Path.GetFileName(f.Name).Equals(name, StringComparison.OrdinalIgnoreCase))) continue;
            var file = erMats.Files.Single(f => Path.GetFileName(f.Name).Equals(name, StringComparison.OrdinalIgnoreCase));
            file.ID = mats.Files.Max(f => f.ID) + 1; mats.Files.Add(file); imported++;
        }
        if (imported > 0)
        {
            Directory.CreateDirectory(Path.Combine(mod, "material"));
            mats.Write(Path.Combine(mod, "material/allmaterial.matbinbnd.dcx"));
        }
        File.WriteAllText(Path.Combine(output, "chr-armor.me3"), """
            profileVersion = "v1"
            savefile = "CHR_MENU_TEST.sl2"
            start_online = false
            [[supports]]
            game = "nightreign"
            [[packages]]
            id = "chr-armor-prototype"
            path = "mod"
            """);
        File.WriteAllText(Path.Combine(output, "manifest.json"), JsonSerializer.Serialize(new {
            experimental = true, skin = baseBody ? "FC_M_0000 base-body assembly: no generated head or hairstyle import" : tarnished ? "Separate model 9100: ER base body/underwear, temporary Knight helmet" : "Wylder default -> ER Knight set", sourceHeader, sourceUnk68,
            model.Header.Version, model.Header.Unk68, nodes = model.Nodes.Count, meshes = model.Meshes.Count,
            textures = textures.Textures.Count, materialsImported = imported, reports,
            limitations = new[] { "Rigid cloth; simulation not ported", "Runtime rendering and deformation unverified", "Appearance only; no defense or animation changes" },
            files = Directory.GetFiles(mod, "*", SearchOption.AllDirectories).Select(p => new {
                path = Path.GetRelativePath(mod, p), sha256 = Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(p))).ToLowerInvariant() })
        }, new JsonSerializerOptions { WriteIndented = true }));
        Console.WriteLine($"Built skeleton/geometry probe: {output}");
        return 0;
    }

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
