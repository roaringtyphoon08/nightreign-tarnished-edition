using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using SoulsFormats;

// hero-own <NR-game-dir> <package> <new-output> <skill-hero 1..10> <ultimate-hero 1..10>
// Copies the package's regulation with the Tarnished's own HeroParam row (11) following the chosen kit, so everything is already correct when the
// character spawns (the engine reads these then):
//   skill:    cooldown (float at 116) and usage count (int at 120); skill title/summary/icon (32,36,40) and description (140)
//   ultimate: ultimate title/summary/icon (44,48,52) and description (144)
// and the arms effect carrier (EquipParamProtector 6100200) third effect: the skill hero's cosmetic tag (7999000 + 10 * (hero - 1)).
// Everything else is verified unchanged.
internal static class HeroOwnRow
{
    public static readonly int[] SkillOffsets = { 32, 36, 40, 140 }, UltimateOffsets = { 44, 48, 52, 144 };
    public const int CooldownOffset = 116, UsageOffset = 120, ArmsRow = 6100200, ArmsThirdSlot = 48, WylderArmTag = 7999000;

    public static bool IsEditedByte(int i) => (i >= CooldownOffset && i < CooldownOffset + 8) || SkillOffsets.Concat(UltimateOffsets).Any(o => i >= o && i < o + 4);

    public static int Run(string[] args)
    {
        var game = Path.GetFullPath(args[1]);
        var package = Path.GetFullPath(args[2]);
        var output = Path.GetFullPath(args[3]);
        int skill = int.Parse(args[4]), ultimate = int.Parse(args[5]);
        if (skill is < 1 or > 10 || ultimate is < 1 or > 10) throw new ArgumentOutOfRangeException(nameof(args));
        if (Directory.Exists(output) || output.StartsWith(game, StringComparison.OrdinalIgnoreCase)) throw new IOException("Choose a new output directory outside the game.");
        NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly, (name, _, _) =>
            name.StartsWith("oo2core_", StringComparison.Ordinal) ? NativeLibrary.Load(Path.Combine(game, name)) : IntPtr.Zero);
        Directory.SetCurrentDirectory(game);
        var binder = SFUtil.DecryptNightreignRegulation(File.ReadAllBytes(Path.Combine(package, "mod", "regulation.bin")));
        var originals = binder.Files.ToDictionary(f => f.Name, f => f.Bytes.ToArray());

        PARAM Open(string table, out PARAMDEF def, out BinderFile file)
        {
            file = binder.Files.Single(f => Path.GetFileName(f.Name.Replace('\\', '/')) == table + ".param");
            var p = PARAM.Read(file.Bytes);
            def = new PARAMDEF { ParamType = p.ParamType, DataVersion = p.ParamdefDataVersion };
            def.Fields.Add(new PARAMDEF.Field(def, PARAMDEF.DefType.dummy8, "payload") { ArrayLength = checked((int)p.DetectedSize) });
            p.ApplyParamdef(def);
            return p;
        }

        var hero = Open("HeroParam", out var heroDef, out var heroFile);
        var skillRow = (byte[])hero.Rows.Single(r => r.ID == skill)["payload"].Value;
        var ultimateRow = (byte[])hero.Rows.Single(r => r.ID == ultimate)["payload"].Value;
        var own = hero.Rows.Single(r => r.ID == 11);
        var payload = (byte[])own["payload"].Value;
        Array.Copy(skillRow, CooldownOffset, payload, CooldownOffset, 8);
        foreach (int o in SkillOffsets) Array.Copy(skillRow, o, payload, o, 4);
        foreach (int o in UltimateOffsets) Array.Copy(ultimateRow, o, payload, o, 4);
        own["payload"].Value = payload;
        heroFile.Bytes = hero.Write();

        var armor = Open("EquipParamProtector", out var armorDef, out var armorFile);
        var arms = armor.Rows.Single(r => r.ID == ArmsRow);
        var armsPayload = (byte[])arms["payload"].Value;
        int armsBefore = BitConverter.ToInt32(armsPayload, ArmsThirdSlot);
        if (armsBefore != -1 && (armsBefore < WylderArmTag || armsBefore > WylderArmTag + 90 || (armsBefore - WylderArmTag) % 10 != 0)) throw new InvalidDataException("Unexpected arms carrier third effect " + armsBefore);
        int armsAfter = WylderArmTag + 10 * (skill - 1); // each hero's cosmetic attachment (Wylder's hook, the Executor's cursed blade, ...) follows the chosen skill hero
        BitConverter.GetBytes(armsAfter).CopyTo(armsPayload, ArmsThirdSlot);
        arms["payload"].Value = armsPayload;
        armorFile.Bytes = armor.Write();

        var encoded = SFUtil.EncryptNightreignRegulation(binder);
        var check = SFUtil.DecryptNightreignRegulation(encoded);
        foreach (var f in check.Files)
            if (f.Name != heroFile.Name && f.Name != armorFile.Name && !f.Bytes.Span.SequenceEqual(originals[f.Name])) throw new InvalidDataException("Unexpected change in " + f.Name);
        void Compare(string table, Func<int, int, bool> allowed)
        {
            var f = binder.Files.Single(x => Path.GetFileName(x.Name.Replace('\\', '/')) == table + ".param");
            var before = PARAM.Read(originals[f.Name]); before.ApplyParamdef(table == "HeroParam" ? heroDef : armorDef);
            var after = PARAM.Read(check.Files.Single(x => x.Name == f.Name).Bytes); after.ApplyParamdef(table == "HeroParam" ? heroDef : armorDef);
            foreach (var r in before.Rows)
            {
                var old = (byte[])r["payload"].Value; var now = (byte[])after.Rows.Single(x => x.ID == r.ID)["payload"].Value;
                for (int i = 0; i < old.Length; i++) if (old[i] != now[i] && !allowed(r.ID, i)) throw new InvalidDataException($"Unexpected byte change in {table} row {r.ID} at {i}");
            }
        }
        Compare("HeroParam", (id, i) => id == 11 && IsEditedByte(i));
        Compare("EquipParamProtector", (id, i) => id == ArmsRow && i >= ArmsThirdSlot && i < ArmsThirdSlot + 4);

        var destination = Path.Combine(output, "mod", "regulation.bin");
        Directory.CreateDirectory(Path.GetDirectoryName(destination)!);
        File.WriteAllBytes(destination, encoded);
        File.WriteAllText(Path.Combine(output, "armor-pieces.json"), JsonSerializer.Serialize(new
        {
            kind = "tarnished-hero-own-row", sets = Array.Empty<object>(), skillHero = skill, ultimateHero = ultimate, armsThirdEffect = armsAfter,
            files = new[] { new { path = "regulation.bin", sha256 = Convert.ToHexString(SHA256.HashData(encoded)).ToLowerInvariant() } }
        }, new JsonSerializerOptions { WriteIndented = true }));
        Console.WriteLine($"Tarnished HeroParam follows skill hero {skill} / ultimate hero {ultimate} (cooldown {BitConverter.ToSingle(skillRow, CooldownOffset)}); arms carrier third effect {armsBefore} -> {armsAfter}");
        return 0;
    }
}
