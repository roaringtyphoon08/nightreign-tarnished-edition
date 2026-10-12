using System.Security.Cryptography;
using System.Text.Json;
using SoulsFormats;

// debug-menu <NR-game-dir> <menu-package-dir> <new-output>
// Adds "Tarnished debug" to the Roundtable garb list (after "Tarnished armor"). It shows values read live from the game: the eight
// attributes plus the gender stat (GetPlayerStat) and whether key hero effects are active (DoesPlayerHaveSpEffect). Entry text is
// chosen by arithmetic in the script: text id = base + function result, so no state per value is needed.
internal static class DebugMenu
{
    private const string Talk = "script/talk/m10_00_00_00.talkesdbnd.dcx";
    private const string Text = "msg/engus/menu_dlc01.msgbnd.dcx";
    private const long GroupId = 2147483644;
    private const int DebugText = 900000120, StatsText = 900000121, EffectsText = 900000122, BackText = 20000009;
    private const int StatBase = 900300000, GenderBase = 900309000, EffectBase = 900310000;
    private static readonly string[] Stats = ["Vigor", "Mind", "Endurance", "Strength", "Dexterity", "Intelligence", "Faith", "Arcane"];
    private static readonly (int Effect, string Name)[] Effects =
        [(99800, "8x Rune Gain"), (705012, "Hero/Player flag"), (602990, "Ult charge on kill"), (102400, "No fall damage")];
    private static readonly JsonSerializerOptions JsonOptions = new() { IncludeFields = true, WriteIndented = true };

    public static int Run(string[] args)
    {
        var game = Path.GetFullPath(args[1]);
        var package = Path.GetFullPath(args[2]);
        var output = Path.GetFullPath(args[3]);
        if (Directory.Exists(output) || output.StartsWith(game, StringComparison.OrdinalIgnoreCase))
            throw new IOException("Choose a new output directory outside the game.");
        System.Runtime.InteropServices.NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly, (name, _, _) =>
            name.StartsWith("oo2core_", StringComparison.Ordinal) ? System.Runtime.InteropServices.NativeLibrary.Load(Path.Combine(game, name)) : IntPtr.Zero);
        Directory.SetCurrentDirectory(game);

        var talk = BND4.Read(Path.Combine(package, "mod", Talk));
        var file = talk.Files.Single(f => f.Name.EndsWith("t615001000.esd"));
        var esd = ESD.Read(file.Bytes);
        var group = esd.StateGroups[GroupId];
        if (group[104].Conditions.Count != 4 || group[101].EntryCommands.Count != 4 || !group.ContainsKey(200) || group.ContainsKey(5000))
            throw new InvalidDataException("Expected a garb script with the armor menu and without the debug menu.");

        var template = group[103];
        byte[] Result(int n) => [0x57, 0x84, 0xA6, ..Imm(n), 0x95, 0xA1];
        ESD.State Clear(long next) { var s = new ESD.State(); s.EntryCommands.Add(new ESD.CommandCall(1, 110)); s.EntryCommands.Add(new ESD.CommandCall(1, 20)); s.Conditions.Add(new ESD.Condition(next, Int(1))); return s; }
        ESD.State Open(long next) { var s = new ESD.State(); s.EntryCommands.Add(new ESD.CommandCall(1, 76, Int(0))); s.Conditions.Add(new ESD.Condition(next, Int(1))); return s; }
        ESD.State Wait(long next) { var s = Clone(template); s.Conditions.Clear(); s.Conditions.Add(Clone(template.Conditions[0])); s.Conditions[0].TargetState = next; return s; }
        ESD.CommandCall Entry(int slot, int text) => new(1, 149, Int(slot), Int(text), Int(-1), Int(0), Int(0));
        // "base + function(arg)" as a script expression (postfix: base, call, add).
        ESD.CommandCall DynamicEntry(int slot, int textBase, int function, int argument) =>
            new(1, 149, Int(slot), [.. Imm(textBase), .. Imm(function), .. Imm(argument), 0x85, 0xA6, 0x8C, 0xA1], Int(-1), Int(0), Int(0));

        group[101].EntryCommands.Insert(3, Entry(4, DebugText));
        var debugChoice = Clone(group[104].Conditions[1]);
        debugChoice.Evaluator = Result(4); debugChoice.TargetState = 5000;
        group[104].Conditions.Insert(3, debugChoice);

        // Top list: Live stats / Live effects / Back.
        group[5000] = Clear(5001);
        group[5001] = new ESD.State();
        group[5001].EntryCommands.Add(Entry(1, StatsText));
        group[5001].EntryCommands.Add(Entry(2, EffectsText));
        group[5001].EntryCommands.Add(Entry(99, BackText));
        group[5001].Conditions.Add(new ESD.Condition(5002, Int(1)));
        group[5002] = Open(5003);
        group[5003] = Wait(5004);
        group[5004] = new ESD.State();
        group[5004].Conditions.Add(new ESD.Condition(5010, Result(1)));
        group[5004].Conditions.Add(new ESD.Condition(5020, Result(2)));
        group[5004].Conditions.Add(new ESD.Condition(100, Int(1)));

        // Live stats: eight attributes and the gender stat, then Back.
        group[5010] = Clear(5011);
        group[5011] = new ESD.State();
        for (int i = 0; i < 8; i++) group[5011].EntryCommands.Add(DynamicEntry(i + 1, StatBase + i * 1000, 104, i));
        group[5011].EntryCommands.Add(DynamicEntry(9, GenderBase, 104, 12));
        group[5011].EntryCommands.Add(Entry(99, BackText));
        group[5011].Conditions.Add(new ESD.Condition(5012, Int(1)));
        group[5012] = Open(5013);
        group[5013] = Wait(5014);
        group[5014] = new ESD.State();
        group[5014].Conditions.Add(new ESD.Condition(5000, Int(1)));

        // Live effects: ON/OFF for the key hero effects, then Back.
        group[5020] = Clear(5021);
        group[5021] = new ESD.State();
        for (int i = 0; i < Effects.Length; i++) group[5021].EntryCommands.Add(DynamicEntry(i + 1, EffectBase + i * 10, 61, Effects[i].Effect));
        group[5021].EntryCommands.Add(Entry(99, BackText));
        group[5021].Conditions.Add(new ESD.Condition(5022, Int(1)));
        group[5022] = Open(5023);
        group[5023] = Wait(5024);
        group[5024] = new ESD.State();
        group[5024].Conditions.Add(new ESD.Condition(5000, Int(1)));
        file.Bytes = esd.Write();

        var text = BND4.Read(Path.Combine(package, "mod", Text));
        var actions = text.Files.Single(f => f.ID == 33);
        var fmg = FMG.Read(actions.Bytes);
        var used = fmg.Entries.Select(e => e.ID).ToHashSet();
        void AddText(int id, string value)
        {
            if (!used.Add(id)) throw new InvalidDataException("Text ID already used: " + id);
            fmg.Entries.Add(new FMG.Entry(fmg, id, value));
        }
        AddText(DebugText, "Tarnished debug");
        AddText(StatsText, "Live stats (read from game)");
        AddText(EffectsText, "Live hero effects");
        for (int i = 0; i < 8; i++)
            for (int v = 0; v < 256; v++) AddText(StatBase + i * 1000 + v, $"{Stats[i]}: {v}");
        for (int v = 0; v < 8; v++) AddText(GenderBase + v, $"Gender stat: {v}");
        for (int i = 0; i < Effects.Length; i++)
        {
            AddText(EffectBase + i * 10, $"{Effects[i].Name}: OFF");
            AddText(EffectBase + i * 10 + 1, $"{Effects[i].Name}: ON");
        }
        fmg.Entries.Sort((a, b) => a.ID.CompareTo(b.ID));
        actions.Bytes = fmg.Write();

        var talkOut = Path.Combine(output, "mod", Talk);
        var textOut = Path.Combine(output, "mod", Text);
        Directory.CreateDirectory(Path.GetDirectoryName(talkOut)!);
        Directory.CreateDirectory(Path.GetDirectoryName(textOut)!);
        talk.Write(talkOut); text.Write(textOut);
        var back = ESD.Read(BND4.Read(talkOut).Files.Single(f => f.Name.EndsWith("t615001000.esd")).Bytes);
        foreach (var pair in esd.StateGroups[GroupId])
            if (!back.StateGroups[GroupId].TryGetValue(pair.Key, out var other) || JsonSerializer.Serialize(other, JsonOptions) != JsonSerializer.Serialize(pair.Value, JsonOptions))
                throw new InvalidDataException("State " + pair.Key + " changed in the ESD round trip.");
        File.WriteAllText(Path.Combine(output, "armor-menu.json"), JsonSerializer.Serialize(new
        {
            kind = "tarnished-debug-menu", sets = Array.Empty<object>(), states = group.Count, texts = used.Count,
            files = new[] { Talk, Text }.Select(p => new { path = p, sha256 = Hash(Path.Combine(output, "mod", p)) })
        }, new JsonSerializerOptions { WriteIndented = true }));
        Console.WriteLine($"Debug menu: {group.Count} states");
        return 0;
    }

    private static T Clone<T>(T value) => JsonSerializer.Deserialize<T>(JsonSerializer.Serialize(value, JsonOptions), JsonOptions)!;
    // One expression operand: small integers are a single byte, larger ones carry four bytes.
    private static byte[] Imm(int value) => value is >= -64 and <= 63 ? [(byte)(value + 0x40)] : [0x82, .. BitConverter.GetBytes(value)];
    private static byte[] Int(int value) => [.. Imm(value), 0xA1];
    private static string Hash(string path) => Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(path))).ToLowerInvariant();
}
