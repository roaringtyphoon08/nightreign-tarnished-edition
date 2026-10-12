using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using SoulsFormats;

// cloth-verbatim <NR-game-dir> <ER-files> <NR-body-template.partsbnd.dcx> <package> <new-output>: every converted armor part of the package
// (hd/bd/am/lg_m|f_<ER model + 10000>) whose Elden Ring source part carries Havok cloth data (_c.hkx) is replaced by the UNCONVERTED Elden
// Ring part: binder entry names renamed to the converted model number, entry contents unchanged (own nodes and bind pose, part skeleton
// .anibnd, cloth .hkx/.clm2, *_Cloth materials). Build 185: the unconverted Ruler's Robe simulated its cloth correctly in Nightreign,
// where the converted cloth pieces (builds 094-101) twisted. Body parts additionally get the Nightreign-only dummy points of the template
// (Wylder's body has 42; Elden Ring bodies have 26 of them), each attached to the bones of the same name. The _l copy is the same file.
internal static class ClothVerbatim
{
    public static int Run(string[] args)
    {
        var game = Path.GetFullPath(args[1]);
        var er = Path.GetFullPath(args[2]);
        var templatePath = Path.GetFullPath(args[3]);
        var package = Path.GetFullPath(args[4]);
        var output = Path.GetFullPath(args[5]);
        if (Directory.Exists(output) || output.StartsWith(game, StringComparison.OrdinalIgnoreCase)) throw new IOException("Choose a new output directory outside the game.");
        NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly, (name, _, _) =>
            name.StartsWith("oo2core_", StringComparison.Ordinal) ? NativeLibrary.Load(Path.Combine(game, name)) : IntPtr.Zero);
        Directory.SetCurrentDirectory(game);
        var template = FLVER2.Read(BND4.Read(templatePath).Files.Single(f => f.Name.EndsWith(".flver")).Bytes);
        var parts = Path.Combine(output, "mod", "parts");
        Directory.CreateDirectory(parts);
        var converted = Directory.GetFiles(Path.Combine(package, "mod", "parts"), "*.partsbnd.dcx")
            .Select(f => Path.GetFileName(f)[..^".partsbnd.dcx".Length])
            .Where(n => System.Text.RegularExpressions.Regex.IsMatch(n, @"^(hd|bd|am|lg)_[mf]_1\d{4}$")).OrderBy(n => n).ToList();
        var pieces = new List<object>(); var refused = new List<string>(); var materials = new SortedSet<string>(StringComparer.OrdinalIgnoreCase);
        int noCloth = 0, noSource = 0;
        foreach (var name in converted)
        {
            var bits = name.Split('_');
            int model = int.Parse(bits[2]) - 10000;
            var sourceStem = $"{bits[0]}_{bits[1]}_{model:0000}";
            var source = Path.Combine(er, "parts", sourceStem + ".partsbnd.dcx");
            if (!File.Exists(source)) { noSource++; continue; }
            var bnd = BND4.Read(source);
            if (!bnd.Files.Any(f => f.Name.EndsWith("_c.hkx", StringComparison.OrdinalIgnoreCase))) { noCloth++; continue; }
            try
            {
                var oldTag = sourceStem.ToUpperInvariant(); var newTag = name.ToUpperInvariant();
                foreach (var f in bnd.Files)
                {
                    if (!f.Name.Contains(oldTag, StringComparison.OrdinalIgnoreCase)) throw new InvalidDataException("Unexpected entry name " + f.Name);
                    f.Name = f.Name.Replace(oldTag, newTag, StringComparison.OrdinalIgnoreCase);
                }
                var flverFile = bnd.Files.Single(f => f.Name.EndsWith(".flver"));
                var flver = FLVER2.Read(flverFile.Bytes);
                foreach (var m in flver.Materials) materials.Add(Path.GetFileNameWithoutExtension(m.MTD));
                int addedDummies = 0, addedNodes = 0;
                if (bits[0] == "bd")
                {
                    var present = flver.Dummies.Select(d => d.ReferenceID).ToHashSet();
                    // Nightreign-only helper nodes the dummies hang on (BD_Model_Dmy_Storage(Pelvis), the spine ballista holder) are copied from
                    // the template with their local transform under the parent of the same name, appended so no existing index moves.
                    int Map(short index)
                    {
                        if (index < 0) return index;
                        var boneName = template.Nodes[index].Name;
                        int found = flver.Nodes.FindIndex(n => n.Name == boneName);
                        if (found >= 0) return found;
                        var source = template.Nodes[index];
                        int parent = source.ParentIndex < 0 ? -1 : Map(source.ParentIndex);
                        var node = new FLVER.Node
                        {
                            Name = source.Name, ParentIndex = (short)parent, Translation = source.Translation, Rotation = source.Rotation, Scale = source.Scale,
                            Flags = source.Flags, BoundingBoxMin = source.BoundingBoxMin, BoundingBoxMax = source.BoundingBoxMax
                        };
                        flver.Nodes.Add(node);
                        int created = flver.Nodes.Count - 1;
                        if (parent >= 0)
                        {
                            var p = flver.Nodes[parent];
                            if (p.FirstChildIndex < 0) p.FirstChildIndex = (short)created;
                            else
                            {
                                int last = p.FirstChildIndex, guard = 0;
                                while (flver.Nodes[last].NextSiblingIndex >= 0 && guard++ < 4096) last = flver.Nodes[last].NextSiblingIndex;
                                flver.Nodes[last].NextSiblingIndex = (short)created; node.PreviousSiblingIndex = (short)last;
                            }
                        }
                        addedNodes++;
                        return created;
                    }
                    foreach (var d in template.Dummies.Where(d => !present.Contains(d.ReferenceID)))
                    {
                        var copy = new FLVER.Dummy(d) { ParentBoneIndex = (short)Map(d.ParentBoneIndex), AttachBoneIndex = (short)Map(d.AttachBoneIndex) };
                        flver.Dummies.Add(copy); addedDummies++;
                    }
                    if (addedDummies > 0)
                    {
                        if (flver.Header.Unk68 == 5) throw new NotSupportedException("This SoulsFormats GX writer does not support the variant-5 length convention.");
                        var meshes = flver.Meshes.Count; var nodes = flver.Nodes.Count; var dummies = flver.Dummies.Count;
                        flverFile.Bytes = flver.Write();
                        var check = FLVER2.Read(flverFile.Bytes);
                        if (check.Meshes.Count != meshes || check.Nodes.Count != nodes || check.Dummies.Count != dummies) throw new InvalidDataException("Round trip failed");
                    }
                }
                var bytes = bnd.Write();
                File.WriteAllBytes(Path.Combine(parts, name + ".partsbnd.dcx"), bytes);
                File.WriteAllBytes(Path.Combine(parts, name + "_l.partsbnd.dcx"), bytes);
                pieces.Add(new { part = name, source = sourceStem, addedDummies, addedNodes });
            }
            catch (Exception e) { refused.Add($"{name}: {e.Message}"); }
        }
        var clothMaterials = materials.Where(m => m.EndsWith("_Cloth", StringComparison.OrdinalIgnoreCase)).ToList();
        File.WriteAllLines(Path.Combine(output, "cloth-materials.txt"), clothMaterials);
        var fileReport = Directory.GetFiles(parts).Select(p => new { path = "parts/" + Path.GetFileName(p), sha256 = Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(p))).ToLowerInvariant() }).ToArray();
        File.WriteAllText(Path.Combine(output, "armor-pieces.json"), JsonSerializer.Serialize(new
        {
            kind = "tarnished-cloth-verbatim", sets = Array.Empty<object>(), pieces, refused, noCloth, noSource, clothMaterials,
            files = fileReport, overrides = fileReport.Select(f => "mod/" + f.path).ToArray()
        }, new JsonSerializerOptions { WriteIndented = true }));
        Console.WriteLine($"{pieces.Count} pieces with cloth data copied unconverted ({pieces.Count(p => (int)p.GetType().GetProperty("addedDummies")!.GetValue(p)! > 0)} bodies got dummies); " +
            $"{noCloth} without cloth data, {noSource} without an ER source, {refused.Count} refused; {clothMaterials.Count} cloth materials referenced");
        foreach (var r in refused.Take(10)) Console.WriteLine("  refused " + r);
        return refused.Count == 0 ? 0 : 2;
    }
}
