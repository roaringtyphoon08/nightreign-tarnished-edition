using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.RegularExpressions;
using SoulsFormats;

// matbin-decloth <NR-game-dir> <NR-files> <package> <new-output>: copies the package's allmaterial.matbinbnd.dcx and ADDS, for every Elden
// Ring armor cloth material (P[HD|BD|AM|LG_M|F_xxxx]..._Cloth, not Nightreign's own hero models 5000..6999) that has no plain-named sibling,
// a copy under the name without `_Cloth` whose shader is the plain one (X_cloth.spx -> X.spx). The game draws nothing for a mesh whose
// material is a cloth material when the part has no cloth data (build 183), so converted parts without cloth data point those meshes at the
// plain sibling (`part-decloth`). Every existing entry stays byte-identical: unconverted pieces with their Elden Ring cloth data
// (`cloth-verbatim`) keep the real cloth materials. (Build 182/184 switched the shader of the existing cloth entries instead; not needed.)
internal static class MatbinDecloth
{
    private static readonly Regex Armor = new(@"^P\[(HD|BD|AM|LG)_[MF]_(\d{4})\]", RegexOptions.Compiled);

    public static int Run(string[] args)
    {
        var game = Path.GetFullPath(args[1]);
        var nr = Path.GetFullPath(args[2]);
        var package = Path.GetFullPath(args[3]);
        var output = Path.GetFullPath(args[4]);
        if (Directory.Exists(output) || output.StartsWith(game, StringComparison.OrdinalIgnoreCase)) throw new IOException("Choose a new output directory outside the game.");
        NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly, (name, _, _) =>
            name.StartsWith("oo2core_", StringComparison.Ordinal) ? NativeLibrary.Load(Path.Combine(game, name)) : IntPtr.Zero);
        Directory.SetCurrentDirectory(game);
        var shaders = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var name in new[] { "shaderbdle", "shaderbdle_dlc01" })
            foreach (var f in BND4.Read(Path.Combine(nr, "shader", name + ".shaderbdlebnd.dcx")).Files)
                shaders.Add(Path.GetFileNameWithoutExtension(f.Name));
        if (shaders.Count < 1000) throw new InvalidDataException("Nightreign shader list looks incomplete.");

        var source = Path.Combine(package, "mod", "material", "allmaterial.matbinbnd.dcx");
        var bnd = BND4.Read(source);
        var originals = bnd.Files.Select(f => f.Bytes.ToArray()).ToList();
        var names = bnd.Files.Select(f => Path.GetFileNameWithoutExtension(f.Name.Replace('\\', '/'))).ToHashSet(StringComparer.OrdinalIgnoreCase);
        var added = new List<object>();
        var plainKept = new List<string>();
        int nextId = bnd.Files.Max(f => f.ID) + 1;
        foreach (var file in bnd.Files.ToList())
        {
            var material = Path.GetFileNameWithoutExtension(file.Name.Replace('\\', '/'));
            var match = Armor.Match(material);
            if (!match.Success || !material.EndsWith("_Cloth", StringComparison.OrdinalIgnoreCase)) continue;
            int model = int.Parse(match.Groups[2].Value);
            if (model >= 5000 && model < 7000) continue;
            var plainName = material[..^"_Cloth".Length];
            if (names.Contains(plainName)) continue;
            var matbin = MATBIN.Read(file.Bytes);
            var before = MATBIN.Read(file.Bytes);
            if (matbin.ShaderPath.EndsWith("_cloth.spx", StringComparison.OrdinalIgnoreCase))
            {
                var plain = matbin.ShaderPath[..^"_cloth.spx".Length] + ".spx";
                if (shaders.Contains(Path.GetFileNameWithoutExtension(plain.Replace('\\', '/')))) matbin.ShaderPath = plain;
                else plainKept.Add(material + " (no plain shader " + Path.GetFileName(plain) + "; copy keeps the cloth shader)");
            }
            var bytes = matbin.Write();
            var check = MATBIN.Read(bytes);
            if (check.SourcePath != before.SourcePath || check.Key != before.Key || check.Params.Count != before.Params.Count || check.Samplers.Count != before.Samplers.Count)
                throw new InvalidDataException("Copy changed more than the shader: " + material);
            for (int p = 0; p < check.Params.Count; p++)
                if (check.Params[p].Name != before.Params[p].Name || check.Params[p].Key != before.Params[p].Key ||
                    JsonSerializer.Serialize(check.Params[p].Value) != JsonSerializer.Serialize(before.Params[p].Value))
                    throw new InvalidDataException($"Parameter changed in {material}: {check.Params[p].Name}");
            var copy = new BinderFile(file.Flags, nextId++, file.Name.Replace(material + ".matbin", plainName + ".matbin", StringComparison.OrdinalIgnoreCase), bytes);
            if (Path.GetFileNameWithoutExtension(copy.Name.Replace('\\', '/')) != plainName) throw new InvalidDataException("Could not rename " + file.Name);
            bnd.Files.Add(copy); names.Add(plainName);
            added.Add(new { id = copy.ID, material = plainName, copyOf = material, shader = Path.GetFileName(check.ShaderPath) });
        }
        var path = Path.Combine(output, "mod", "material", "allmaterial.matbinbnd.dcx");
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllBytes(path, bnd.Write());
        var reread = BND4.Read(path);
        if (reread.Files.Count != originals.Count + added.Count) throw new InvalidDataException("Entry count changed");
        for (int i = 0; i < originals.Count; i++)
            if (reread.Files[i].ID != bnd.Files[i].ID || reread.Files[i].Name != bnd.Files[i].Name || !reread.Files[i].Bytes.Span.SequenceEqual(originals[i]))
                throw new InvalidDataException("Existing entry changed: " + reread.Files[i].Name);
        File.WriteAllText(Path.Combine(output, "armor-pieces.json"), JsonSerializer.Serialize(new
        {
            kind = "tarnished-matbin-decloth", sets = Array.Empty<object>(), addedCount = added.Count, added, plainKept,
            files = new[] { new { path = "material/allmaterial.matbinbnd.dcx", sha256 = Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(path))).ToLowerInvariant() } }
        }, new JsonSerializerOptions { WriteIndented = true }));
        Console.WriteLine($"Added {added.Count} plain siblings for armor cloth materials; all {originals.Count} existing entries byte-identical");
        foreach (var s in plainKept) Console.WriteLine("  " + s);
        return 0;
    }
}
