using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using SoulsFormats;

// A regulation delta for the single registered prototype, never a native-hero stat edit.
internal static class CustomStatPatcher
{
    internal const string ExeHash = "9545e8732919bb6a63904cb73223641b3c4f9a67869be5722612acca413e8b3a";
    internal static readonly string[] Fields = ["statVigor", "statMind", "statEndurance", "statStrength",
        "statDexterity", "statIntelligence", "statFaith", "statArcane"];
    internal static readonly int[] Levels = [1, 2, 12, 15];
    internal sealed record Plan(string SourceHash, ulong Version, int TargetBase, int[][] Stats);

    internal static void Require(bool condition, string message)
    { if (!condition) throw new InvalidDataException(message); }
    internal static string Hash(ReadOnlySpan<byte> bytes) => Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant();
    internal static void Keys(JsonElement value, params string[] names)
    {
        Require(value.ValueKind == JsonValueKind.Object, "Expected JSON object");
        var actual = value.EnumerateObject().Select(p => p.Name).ToArray();
        Require(actual.Length == names.Length && actual.Distinct().Count() == actual.Length
            && actual.ToHashSet().SetEquals(names), "Unknown, missing or duplicate plan fields");
    }
    internal static Plan ReadPlan(ReadOnlyMemory<byte> bytes)
    {
        using var document = JsonDocument.Parse(bytes);
        var root = document.RootElement;
        Keys(root, "formatVersion", "kind", "sourceSha256", "regulationVersion", "heroId", "sourceHeroId",
            "sourceStatusBase", "targetStatusBase", "checkpointStats");
        Require(root.GetProperty("formatVersion").GetInt32() == 1
            && root.GetProperty("kind").GetString() == "custom-hero-stat-isolation", "Unsupported custom stat plan");
        Require(root.GetProperty("heroId").GetInt32() == 11 && root.GetProperty("sourceHeroId").GetInt32() == 1
            && root.GetProperty("sourceStatusBase").GetInt32() == 10000, "Only prototype11 from Wylder checkpoints is supported");
        var hash = root.GetProperty("sourceSha256").GetString()!;
        Require(hash.Length == 64 && hash.All(c => c is >= '0' and <= '9' or >= 'a' and <= 'f'), "Expected lowercase source SHA256");
        int target = root.GetProperty("targetStatusBase").GetInt32();
        Require(target >= 110000 && target <= int.MaxValue - 3, "Private status block is outside supported range");
        var points = root.GetProperty("checkpointStats");
        Require(points.ValueKind == JsonValueKind.Array && points.GetArrayLength() == 4, "Exactly four native checkpoints required");
        var stats = new int[4][];
        for (int i = 0; i < 4; ++i)
        {
            var point = points[i]; Keys(point, "level", "stats");
            Require(point.GetProperty("level").GetInt32() == Levels[i], "Checkpoint order must be 1,2,12,15");
            var values = point.GetProperty("stats"); Keys(values, Fields);
            stats[i] = Fields.Select(f => values.GetProperty(f).GetInt32()).ToArray();
            Require(stats[i].All(v => v is >= 1 and <= 99), "Every attribute must be an integer from1 through99");
            if (i != 0) Require(stats[i].Where((v, j) => v < stats[i - 1][j]).Count() == 0, "Attributes cannot decrease");
        }
        Require(stats[3].Sum() == 225, "Level15 must total225");
        return new Plan(hash, root.GetProperty("regulationVersion").GetUInt64(), target, stats);
    }

    internal static PARAM Exact(byte[] bytes, string assets, string name, ulong version)
    {
        var p = PARAM.Read(bytes);
        var def = PARAMDEF.XmlDeserialize(Path.Combine(assets, "Defs", name + ".xml"), true)
            .GetFilteredParamdefForRegulationVersion(version);
        Require(p.ParamdefDataVersion == def.DataVersion && p.ApplyParamdefCarefully(def), "Unsupported exact schema: " + name);
        Require(p.Rows.Select(r => r.ID).Distinct().Count() == p.Rows.Count, "Duplicate row IDs: " + name);
        Require(p.Write().AsSpan().SequenceEqual(bytes), "Baseline cannot round-trip exactly: " + name);
        return p;
    }
    internal static PARAM Opaque(byte[] bytes)
    {
        var p = PARAM.Read(bytes);
        Require(p.DetectedSize > 0, "Cannot read opaque row size");
        var def = new PARAMDEF { ParamType = p.ParamType, DataVersion = p.ParamdefDataVersion };
        def.Fields.Add(new PARAMDEF.Field(def, PARAMDEF.DefType.dummy8, "payload") { ArrayLength = checked((int)p.DetectedSize) });
        p.ApplyParamdef(def); return p;
    }
    internal static byte[] Payload(PARAM.Row row) => (byte[])row["payload"].Value;
    internal static bool Equal(object a, object b) => a is byte[] x && b is byte[] y ? x.AsSpan().SequenceEqual(y) : Equals(a, b);
    internal static void Header(PARAM a, PARAM b)
    {
        Require(a.BigEndian == b.BigEndian && a.Format2D == b.Format2D && a.Format2E == b.Format2E
            && a.ParamdefFormatVersion == b.ParamdefFormatVersion && a.Unk06 == b.Unk06
            && a.ParamdefDataVersion == b.ParamdefDataVersion && a.ParamType == b.ParamType
            && a.DetectedSize == b.DetectedSize, "Parameter header/schema changed");
        // Row count and physical offsets necessarily change when rows are appended.
    }
    internal static (byte[] Heroes, byte[] Status) PatchTables(byte[] heroBytes, byte[] statusBytes, string assets, Plan plan)
    {
        var heroes = Exact(heroBytes, assets, "HeroParam", plan.Version);
        var status = Exact(statusBytes, assets, "HeroStatusParam", plan.Version);
        Require(heroes.ParamdefDataVersion == 1 && heroes.DetectedSize == 176
            && status.ParamdefDataVersion == 2 && status.DetectedSize == 28, "Unsupported pinned table layout");
        Require(heroes[1] != null && heroes[11] != null, "Native Wylder and registered prototype11 required");
        Require(Convert.ToInt32(heroes[1]["heroStatusParamId"].Value) == 10000
            && Convert.ToInt32(heroes[11]["heroStatusParamId"].Value) == 10000, "Unexpected native/prototype status linkage; refuse reapplication");
        foreach (var row in heroes.Rows)
        {
            long start = Convert.ToInt32(row["heroStatusParamId"].Value);
            Require(start + 3 < plan.TargetBase || start > (long)plan.TargetBase + 3, "Private block overlaps an existing hero reference");
        }
        for (int i = 0; i < 4; ++i)
        {
            Require(status[plan.TargetBase + i] == null, "Private row ID occupied");
            Require(status[10000 + i] != null && Convert.ToInt32(status[10000 + i]["totalLevel"].Value) == Levels[i], "Unsupported Wylder checkpoint layout");
        }
        for (int i = 0; i < 4; ++i)
        {
            var row = new PARAM.Row(status[10000 + i]) { ID = plan.TargetBase + i };
            foreach (var cell in row.Cells) if (cell.Value is byte[] value) cell.Value = value.ToArray();
            for (int j = 0; j < Fields.Length; ++j) row[Fields[j]].Value = checked((sbyte)plan.Stats[i][j]);
            status.Rows.Add(row);
        }
        status.Rows.Sort((a, b) => a.ID.CompareTo(b.ID));
        heroes[11]["heroStatusParamId"].Value = plan.TargetBase;
        var output = (heroes.Write(), status.Write());
        VerifyTables(heroBytes, statusBytes, output.Item1, output.Item2, assets, plan);
        return output;
    }

    internal static void VerifyTables(byte[] heroBefore, byte[] statusBefore, byte[] heroAfter, byte[] statusAfter, string assets, Plan plan)
    {
        var oldHeroes = Opaque(heroBefore); var newHeroes = Opaque(heroAfter);
        var oldStatus = Opaque(statusBefore); var newStatus = Opaque(statusAfter);
        Header(oldHeroes, newHeroes); Header(oldStatus, newStatus);
        Require(newHeroes.Rows.Count == oldHeroes.Rows.Count && newStatus.Rows.Count == oldStatus.Rows.Count + 4, "Unexpected row counts");
        Require(oldHeroes.Rows.Select(r => r.ID).SequenceEqual(newHeroes.Rows.Select(r => r.ID)), "Hero row order changed");
        var oldStatusIds = oldStatus.Rows.Select(r => r.ID).ToHashSet();
        Require(oldStatus.Rows.Select(r => r.ID).SequenceEqual(newStatus.Rows.Where(r => oldStatusIds.Contains(r.ID)).Select(r => r.ID)), "Original status row order changed");
        foreach (var old in oldHeroes.Rows)
        {
            var row = newHeroes[old.ID]; Require(row != null && row.Name == old.Name, "Hero row removed/renamed");
            if (old.ID != 11) Require(Payload(row!).AsSpan().SequenceEqual(Payload(old)), "Native hero payload changed");
        }
        foreach (var old in oldStatus.Rows)
        {
            var row = newStatus[old.ID]; Require(row != null && row.Name == old.Name
                && Payload(row).AsSpan().SequenceEqual(Payload(old)), "Original status row changed");
        }
        var oldTyped = Exact(heroBefore, assets, "HeroParam", plan.Version);
        var newTyped = Exact(heroAfter, assets, "HeroParam", plan.Version);
        foreach (var cell in oldTyped[11].Cells)
            Require(Equal(cell.Def.InternalName == "heroStatusParamId" ? plan.TargetBase : cell.Value,
                newTyped[11][cell.Def.InternalName].Value), "Unexpected prototype hero field change");
        var typedStatus = Exact(statusAfter, assets, "HeroStatusParam", plan.Version);
        var oldTypedStatus = Exact(statusBefore, assets, "HeroStatusParam", plan.Version);
        for (int i = 0; i < 4; ++i)
        {
            var row = typedStatus[plan.TargetBase + i];
            Require(row != null && row.Name == oldTypedStatus[10000 + i].Name, "Private checkpoint missing/renamed");
            foreach (var cell in oldTypedStatus[10000 + i].Cells)
            {
                int field = Array.IndexOf(Fields, cell.Def.InternalName);
                object expected = field < 0 ? cell.Value : (sbyte)plan.Stats[i][field];
                Require(Equal(expected, row![cell.Def.InternalName].Value), "Private non-stat field or target attribute changed");
            }
        }
    }
    internal static BinderFile Find(BND4 b, string name) => b.Files.Single(f => f.Name.Replace('\\', '/').Split('/').Last() == name + ".param");
    internal static void NoLinks(string path)
    {
        for (var entry = new FileInfo(Path.GetFullPath(path)); entry != null; entry = entry.Directory == null ? null : new FileInfo(entry.Directory.FullName))
            if ((File.Exists(entry.FullName) || Directory.Exists(entry.FullName)) && (File.GetAttributes(entry.FullName) & FileAttributes.ReparsePoint) != 0)
                throw new IOException("Reparse path refused: " + entry.FullName);
    }
    internal static void Configure(string game)
    {
        Require(Hash(File.ReadAllBytes(Path.Combine(game, "nightreign.exe"))) == ExeHash, "Unsupported executable");
        NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly, (name, _, _) => name.StartsWith("oo2core_", StringComparison.Ordinal)
            ? NativeLibrary.Load(Path.Combine(game, name)) : IntPtr.Zero);
        Directory.SetCurrentDirectory(game);
    }
    public static int Run(string[] args)
    {
        var workspace = Path.GetFullPath(Directory.GetCurrentDirectory());
        var game = Path.GetFullPath(args[1]); var assets = Path.GetFullPath(args[2]);
        var source = Path.Combine(Path.GetFullPath(args[3]), "mod", "regulation.bin");
        var planPath = Path.GetFullPath(args[4]); var output = Path.GetFullPath(args[5]);
        foreach (var p in new[] { game, assets, source, planPath, output }) NoLinks(p);
        Require(new[] { "local", "dist" }.Any(d => output.StartsWith(Path.Combine(workspace, d) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)), "Output must be a fresh workspace local/dist subdirectory");
        Require(!Directory.Exists(output) && !File.Exists(output), "Output already exists");
        Require(!output.StartsWith(game + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase), "No output inside game installation");
        var original = File.ReadAllBytes(source); var planBytes = File.ReadAllBytes(planPath); var plan = ReadPlan(planBytes);
        Require(Hash(original) == plan.SourceHash, "Source regulation hash differs from plan");
        Configure(game);
        var binder = SFUtil.DecryptNightreignRegulation(original);
        Require(ulong.Parse(binder.Version) == plan.Version, "Regulation version mismatch");
        var before = binder.Files.ToDictionary(f => f.ID, f => (f.Name, f.Flags, Bytes: f.Bytes.ToArray()));
        var hero = Find(binder, "HeroParam"); var status = Find(binder, "HeroStatusParam");
        var init = Opaque(Find(binder, "CharaInitParam").Bytes.ToArray());
        Require(init.ParamdefDataVersion == 4 && init.DetectedSize == 320 && init[51000] != null && Payload(init[51000])[0xde] == 11,
            "Prototype preset51000/hero11 identity required");
        var patched = PatchTables(hero.Bytes.ToArray(), status.Bytes.ToArray(), assets, plan);
        hero.Bytes = patched.Heroes; status.Bytes = patched.Status;
        var encoded = SFUtil.EncryptNightreignRegulation(binder, SHA256.HashData(planBytes)[..16]);
        var check = SFUtil.DecryptNightreignRegulation(encoded);
        Require(check.Version == binder.Version && check.Format == binder.Format && check.Unk04 == binder.Unk04
            && check.Unk05 == binder.Unk05 && check.BigEndian == binder.BigEndian && check.BitBigEndian == binder.BitBigEndian
            && check.Unicode == binder.Unicode && check.Extended == binder.Extended && check.Files.Count == binder.Files.Count
            && check.Files.Select(f => f.ID).SequenceEqual(binder.Files.Select(f => f.ID)), "Binder metadata/order changed");
        foreach (var file in check.Files)
        {
            var old = before[file.ID]; Require(file.Name == old.Name && file.Flags == old.Flags, "Binder file metadata changed");
            var expected = file.ID == hero.ID ? patched.Heroes : file.ID == status.ID ? patched.Status : old.Bytes;
            Require(file.Bytes.Span.SequenceEqual(expected), "Unexpected binder payload change: " + file.Name);
        }
        VerifyTables(before[hero.ID].Bytes, before[status.ID].Bytes, Find(check, "HeroParam").Bytes.ToArray(), Find(check, "HeroStatusParam").Bytes.ToArray(), assets, plan);
        Require(Hash(File.ReadAllBytes(source)) == plan.SourceHash && File.ReadAllBytes(planPath).AsSpan().SequenceEqual(planBytes), "Inputs changed during build");
        Directory.CreateDirectory(Path.Combine(output, "mod"));
        File.WriteAllBytes(Path.Combine(output, "mod", "regulation.bin"), encoded);
        File.WriteAllBytes(Path.Combine(output, "plan.json"), planBytes);
        var proof = new { kind = "custom-hero-stat-isolation", formatVersion = 1, sourcePath = source, sourceSha256 = plan.SourceHash,
            exeSha256 = ExeHash, planSha256 = Hash(planBytes), outputSha256 = Hash(encoded), regulationVersion = plan.Version,
            heroId = 11, presetId = 51000, sourceStatusBase = 10000, targetStatusBase = plan.TargetBase,
            levels = Levels, checkpointStats = plan.Stats, nativeRowsByteIdentical = true, prototypeOnlyHeroField = "heroStatusParamId",
            unrelatedBinderPayloadsByteIdentical = true, copiedNonStatFieldsUnchanged = true, semanticHeadersPreserved = true,
            heroDefinitionSha256 = Hash(File.ReadAllBytes(Path.Combine(assets, "Defs/HeroParam.xml"))),
            statusDefinitionSha256 = Hash(File.ReadAllBytes(Path.Combine(assets, "Defs/HeroStatusParam.xml"))),
            limitations = new[] { "Regulation delta only; not a standalone launch package", "No live application or game save writes",
                "Native intermediate-level interpolation and runtime private-block lookup unverified", "No abilities, equipment, armor, relic or appearance changes" } };
        File.WriteAllText(Path.Combine(output, "verification.json"), JsonSerializer.Serialize(proof, new JsonSerializerOptions { WriteIndented = true }) + "\n");
        Console.WriteLine("Verified prototype11-only status block " + plan.TargetBase + "; native Wylder unchanged. " + output);
        return 0;
    }
}
