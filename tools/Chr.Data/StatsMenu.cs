using System.Security.Cryptography;
using System.Text.Json;
using SoulsFormats;

// stats-menu <NR-game-dir> <menu-package-dir> <flagBase> <new-output>
// Adds "Tarnished stats" to the Roundtable garb list (after "Tarnished debug"). The list shows the eight level-15 attributes with
// live values; choosing one opens +1/+5/+10/-1/-5/-10 controls, and a Refund/Reset entry covers the all-at-once changes. The script
// only records a request in event flags and waits for the runtime to clear it; the runtime does the arithmetic and enforces the
// point budget, then publishes the new values as flags, which the menu text reads back (text id = base + value bits).
internal static class StatsMenu
{
    private const string Talk = "script/talk/m10_00_00_00.talkesdbnd.dcx";
    private const string Text = "msg/engus/menu_dlc01.msgbnd.dcx";
    private const long GroupId = 2147483644;
    private const int MenuText = 900000130, OpTextBase = 900000140, RefundText = 900000146, ResetText = 900000147, BackText = 20000009;
    private const int StatBase = 900400000, LeftBase = 900408000, RefundRowBase = 900409000;
    private static readonly string[] Stats = ["Vigor", "Mind", "Endurance", "Strength", "Dexterity", "Intelligence", "Faith", "Arcane"];
    private static readonly string[] Ops = ["+1", "+5", "+10", "-1", "-5", "-10"];
    private static readonly JsonSerializerOptions JsonOptions = new() { IncludeFields = true, WriteIndented = true };

    public static int Run(string[] args)
    {
        var game = Path.GetFullPath(args[1]);
        var package = Path.GetFullPath(args[2]);
        int flagBase = int.Parse(args[3]);
        var output = Path.GetFullPath(args[4]);
        if (Directory.Exists(output) || output.StartsWith(game, StringComparison.OrdinalIgnoreCase))
            throw new IOException("Choose a new output directory outside the game.");
        System.Runtime.InteropServices.NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly, (name, _, _) =>
            name.StartsWith("oo2core_", StringComparison.Ordinal) ? System.Runtime.InteropServices.NativeLibrary.Load(Path.Combine(game, name)) : IntPtr.Zero);
        Directory.SetCurrentDirectory(game);

        // Flag layout shared with the runtime (hero_stats.cpp).
        int statFlags = flagBase + 128, leftFlags = statFlags + 64, opFlags = statFlags + 81, attributeFlags = statFlags + 85, pendingFlag = statFlags + 88;

        var talk = BND4.Read(Path.Combine(package, "mod", Talk));
        var file = talk.Files.Single(f => f.Name.EndsWith("t615001000.esd"));
        var esd = ESD.Read(file.Bytes);
        var group = esd.StateGroups[GroupId];
        if (group[104].Conditions.Count != 5 || group[101].EntryCommands.Count != 5 || !group.ContainsKey(5000) || group.ContainsKey(6000))
            throw new InvalidDataException("Expected a garb script with the armor and debug menus and without the stats menu.");

        var template = group[103];
        byte[] Result(int n) => [0x57, 0x84, 0xA6, ..Imm(n), 0x95, 0xA1];
        byte[] Elapsed(float seconds) => [0x82, 0x67, 0x00, 0x00, 0x00, 0x84, 0xA6, 0x80, .. BitConverter.GetBytes(seconds), 0x94, 0xA1];
        byte[] FlagClear(int flag) => [.. Imm(15), .. Imm(flag), 0x85, 0xA6, 0x40, 0x95, 0xA1];
        ESD.State Clear(long next) { var s = new ESD.State(); s.EntryCommands.Add(new ESD.CommandCall(1, 110)); s.EntryCommands.Add(new ESD.CommandCall(1, 20)); s.Conditions.Add(new ESD.Condition(next, Int(1))); return s; }
        ESD.State Open(long next) { var s = new ESD.State(); s.EntryCommands.Add(new ESD.CommandCall(1, 76, Int(0))); s.Conditions.Add(new ESD.Condition(next, Int(1))); return s; }
        ESD.State Wait(long next) { var s = Clone(template); s.Conditions.Clear(); s.Conditions.Add(Clone(template.Conditions[0])); s.Conditions[0].TargetState = next; return s; }
        ESD.CommandCall Entry(int slot, int text) => new(1, 149, Int(slot), Int(text), Int(-1), Int(0), Int(0));
        // Entry whose text id is base + (the value stored in `bits` event flags starting at firstFlag).
        ESD.CommandCall BitsEntry(int slot, int textBase, int firstFlag, int bits)
        {
            var expression = new List<byte>(Imm(textBase));
            for (int b = 0; b < bits; b++)
                expression.AddRange([.. Imm(15), .. Imm(firstFlag + b), 0x85, 0xA6, .. Imm(1 << b), 0x8F, 0x8C]);
            expression.Add(0xA1);
            return new(1, 149, Int(slot), expression.ToArray(), Int(-1), Int(0), Int(0));
        }
        ESD.CommandCall SetFlag(int flag, int value) => new(1, 11, Int(flag), Int(value));
        // A wait for the runtime to clear the pending flag, with a two-second escape if it never does.
        ESD.State WaitForRuntime(long next) { var s = new ESD.State(); s.Conditions.Add(new ESD.Condition(next, FlagClear(pendingFlag))); s.Conditions.Add(new ESD.Condition(next, Elapsed(2.0f))); return s; }
        ESD.State Request(int op, int attribute, long next)
        {
            var s = new ESD.State();
            for (int b = 0; b < 4; b++) s.EntryCommands.Add(SetFlag(opFlags + b, (op >> b) & 1));
            for (int b = 0; b < 3; b++) s.EntryCommands.Add(SetFlag(attributeFlags + b, (attribute >> b) & 1));
            s.EntryCommands.Add(SetFlag(pendingFlag, 1));
            s.Conditions.Add(new ESD.Condition(next, Int(1)));
            return s;
        }

        group[101].EntryCommands.Insert(4, Entry(5, MenuText));
        var choice = Clone(group[104].Conditions[1]);
        choice.Evaluator = Result(5); choice.TargetState = 6000;
        group[104].Conditions.Insert(4, choice);

        // List of attributes: eight lines, the refund/reset row (shows the points left) and Back.
        group[6000] = Clear(6001);
        group[6001] = new ESD.State();
        for (int s = 0; s < 8; s++) group[6001].EntryCommands.Add(BitsEntry(s + 1, StatBase + s * 1000, statFlags + s * 8, 7));
        group[6001].EntryCommands.Add(BitsEntry(9, RefundRowBase, leftFlags, 8));
        group[6001].EntryCommands.Add(Entry(99, BackText));
        group[6001].Conditions.Add(new ESD.Condition(6002, Int(1)));
        group[6002] = Open(6003);
        group[6003] = Wait(6004);
        group[6004] = new ESD.State();
        for (int s = 0; s < 8; s++) group[6004].Conditions.Add(new ESD.Condition(6100 + s * 100, Result(s + 1)));
        group[6004].Conditions.Add(new ESD.Condition(6050, Result(9)));
        group[6004].Conditions.Add(new ESD.Condition(100, Int(1)));

        // Refund / Reset.
        group[6050] = Clear(6051);
        group[6051] = new ESD.State();
        group[6051].EntryCommands.Add(Entry(1, RefundText));
        group[6051].EntryCommands.Add(Entry(2, ResetText));
        group[6051].EntryCommands.Add(Entry(99, BackText));
        group[6051].Conditions.Add(new ESD.Condition(6052, Int(1)));
        group[6052] = Open(6053);
        group[6053] = Wait(6054);
        group[6054] = new ESD.State();
        group[6054].Conditions.Add(new ESD.Condition(6060, Result(1)));
        group[6054].Conditions.Add(new ESD.Condition(6061, Result(2)));
        group[6054].Conditions.Add(new ESD.Condition(6000, Int(1)));
        group[6060] = Request(7, 0, 6062);
        group[6061] = Request(8, 0, 6062);
        group[6062] = WaitForRuntime(6000);

        // One control list per attribute: its value, the points left, six adjustments and Back.
        for (int s = 0; s < 8; s++)
        {
            long b = 6100 + s * 100;
            group[b] = Clear(b + 1);
            group[b + 1] = new ESD.State();
            group[b + 1].EntryCommands.Add(BitsEntry(1, StatBase + s * 1000, statFlags + s * 8, 7));
            group[b + 1].EntryCommands.Add(BitsEntry(2, LeftBase, leftFlags, 8));
            for (int k = 0; k < 6; k++) group[b + 1].EntryCommands.Add(Entry(k + 3, OpTextBase + k));
            group[b + 1].EntryCommands.Add(Entry(99, BackText));
            group[b + 1].Conditions.Add(new ESD.Condition(b + 2, Int(1)));
            group[b + 2] = Open(b + 3);
            group[b + 3] = Wait(b + 4);
            group[b + 4] = new ESD.State();
            group[b + 4].Conditions.Add(new ESD.Condition(b, Result(1)));
            group[b + 4].Conditions.Add(new ESD.Condition(b, Result(2)));
            for (int k = 0; k < 6; k++) group[b + 4].Conditions.Add(new ESD.Condition(b + 10 + k, Result(k + 3)));
            group[b + 4].Conditions.Add(new ESD.Condition(6000, Int(1)));
            for (int k = 0; k < 6; k++) group[b + 10 + k] = Request(k + 1, s, b + 20);
            group[b + 20] = WaitForRuntime(b);
        }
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
        AddText(MenuText, "Tarnished stats");
        for (int k = 0; k < 6; k++) AddText(OpTextBase + k, Ops[k]);
        AddText(RefundText, "Refund all (every stat to 10)");
        AddText(ResetText, "Reset (26 in every stat)");
        for (int s = 0; s < 8; s++)
            for (int v = 0; v < 128; v++) AddText(StatBase + s * 1000 + v, $"{Stats[s]}: {v}");
        for (int v = 0; v < 256; v++)
        {
            AddText(LeftBase + v, $"Points left: {v}");
            AddText(RefundRowBase + v, $"Refund / Reset ({v} points free)");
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
            kind = "tarnished-stats-menu", sets = Array.Empty<object>(), flagBase, states = group.Count, texts = used.Count,
            files = new[] { Talk, Text }.Select(p => new { path = p, sha256 = Hash(Path.Combine(output, "mod", p)) })
        }, new JsonSerializerOptions { WriteIndented = true }));
        Console.WriteLine($"Stats menu: {group.Count} states, {used.Count} texts");
        return 0;
    }

    private static T Clone<T>(T value) => JsonSerializer.Deserialize<T>(JsonSerializer.Serialize(value, JsonOptions), JsonOptions)!;
    private static byte[] Imm(int value) => value is >= -64 and <= 63 ? [(byte)(value + 0x40)] : [0x82, .. BitConverter.GetBytes(value)];
    private static byte[] Int(int value) => [.. Imm(value), 0xA1];
    private static string Hash(string path) => Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(path))).ToLowerInvariant();
}
