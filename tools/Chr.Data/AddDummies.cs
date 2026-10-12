using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using SoulsFormats;

// add-dummies <NR-game-dir> <template.partsbnd.dcx> <new-output> <source-package-dir> [<source-package-dir> ...]
// Copies the template's FLVER dummy points (attachment points for bullets, effects and weapons; Wylder's body has 42) into every body part
// (bd_*_*.partsbnd.dcx) found under <source>/mod/parts that has none. Sources are processed in order and a later source replaces an earlier
// output of the same name. Each dummy references bones by index, so a target is refused unless the referenced bones carry the same names.
internal static class AddDummies
{
    public static int Run(string[] args)
    {
        var game = Path.GetFullPath(args[1]);
        var templatePath = Path.GetFullPath(args[2]);
        var output = Path.GetFullPath(args[3]);
        var sources = args.Skip(4).Select(Path.GetFullPath).ToList();
        if (Directory.Exists(output) || output.StartsWith(game, StringComparison.OrdinalIgnoreCase))
            throw new IOException("Choose a new output directory outside the game.");
        NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly, (name, _, _) =>
            name.StartsWith("oo2core_", StringComparison.Ordinal) ? NativeLibrary.Load(Path.Combine(game, name)) : IntPtr.Zero);
        Directory.SetCurrentDirectory(game);
        var template = FLVER2.Read(BND4.Read(templatePath).Files.Single(f => f.Name.EndsWith(".flver")).Bytes);
        if (template.Dummies.Count == 0) throw new InvalidDataException("Template has no dummies.");
        var needed = template.Dummies.SelectMany(d => new[] { (int)d.ParentBoneIndex, (int)d.AttachBoneIndex }).Where(i => i >= 0).Distinct().OrderBy(i => i).ToList();
        var mod = Path.Combine(output, "mod", "parts");
        Directory.CreateDirectory(mod);
        int done = 0, skipped = 0, refused = 0;
        var refusedNames = new List<string>();
        foreach (var source in sources)
        {
            var parts = Path.Combine(source, "mod", "parts");
            var files = Directory.GetFiles(parts, "bd_*_*.partsbnd.dcx");
            Console.WriteLine($"{source}: {files.Length} body parts");
            Parallel.ForEach(files, new ParallelOptions { MaxDegreeOfParallelism = 4 }, file =>
            {
                try
                {
                    var bnd = BND4.Read(file);
                    var flverFile = bnd.Files.Single(f => f.Name.EndsWith(".flver"));
                    var flver = FLVER2.Read(flverFile.Bytes);
                    if (flver.Dummies.Count != 0) { Interlocked.Increment(ref skipped); return; }
                    foreach (int i in needed)
                        if (i >= flver.Nodes.Count || flver.Nodes[i].Name != template.Nodes[i].Name) throw new InvalidDataException($"Bone {i} differs ({template.Nodes[i].Name}).");
                    foreach (var d in template.Dummies) flver.Dummies.Add(new FLVER.Dummy(d));
                    flverFile.Bytes = flver.Write();
                    var check = FLVER2.Read(flverFile.Bytes);
                    if (check.Dummies.Count != template.Dummies.Count || check.Meshes.Count != flver.Meshes.Count || check.Nodes.Count != flver.Nodes.Count)
                        throw new InvalidDataException("Round-trip verification failed.");
                    var destination = Path.Combine(mod, Path.GetFileName(file));
                    lock (mod) { bnd.Write(destination); }
                    Interlocked.Increment(ref done);
                }
                catch (Exception e)
                {
                    lock (refusedNames) { refusedNames.Add($"{Path.GetFileName(file)}: {e.Message}"); }
                    Interlocked.Increment(ref refused);
                }
            });
        }
        var fileReport = Directory.GetFiles(mod).Select(p => new { path = "parts/" + Path.GetFileName(p), sha256 = Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(p))).ToLowerInvariant() }).ToArray();
        File.WriteAllText(Path.Combine(output, "armor-pieces.json"), JsonSerializer.Serialize(new
        {
            kind = "tarnished-body-dummies", sets = Array.Empty<object>(), dummies = template.Dummies.Count, written = done, alreadyHadDummies = skipped, refused, refusedNames, files = fileReport, overrides = fileReport.Select(f => "mod/" + f.path).ToArray()
        }, new JsonSerializerOptions { WriteIndented = true }));
        Console.WriteLine($"Dummies added to {done} body parts ({skipped} already had some, {refused} refused)");
        foreach (var r in refusedNames.Take(5)) Console.WriteLine("  refused " + r);
        return refused == 0 ? 0 : 2;
    }
}
