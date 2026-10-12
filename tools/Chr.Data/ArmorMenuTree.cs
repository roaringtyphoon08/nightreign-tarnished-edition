using System.Security.Cryptography;
using System.Text.Json;
using SoulsFormats;

// armor-menu-tree <NR-game-dir> <input-package> <flagBase> <armor-pieces.json> <new-output>
// Like armor-menu, but for hundreds of individually converted pieces. Each slot gets a tree of short lists (at most eight choices
// per list plus Back, and "None" at the top) built from the pieces in the report's order. A choice stores the piece's 1-based index
// in the slot as ten event flags: flag(slot, bit) = flagBase + slot * 16 + 1 + bit; flag(slot, 0) marks the slot as menu-controlled.
// flagBase + 62 is the "remove armor while a garb screen opens" flag.
internal static class ArmorMenuTree
{
    private const string Talk = "script/talk/m10_00_00_00.talkesdbnd.dcx";
    private const string Text = "msg/engus/menu_dlc01.msgbnd.dcx";
    private const long GroupId = 2147483644;
    private const int ArmorText = 900000102, SlotText = 900000103, ClearText = 900000107, NoneText = 900000108, BackText = 20000009;
    private const int PieceText = 900100000, GroupText = 900200000, LeafSize = 8, Branch = 7, Bits = 10;
    private static readonly string[] Slots = ["Head", "Body", "Arms", "Legs"];
    private static readonly JsonSerializerOptions JsonOptions = new() { IncludeFields = true, WriteIndented = true };

    public static int Run(string[] args)
    {
        var game = Path.GetFullPath(args[1]);
        var package = Path.GetFullPath(args[2]);
        int flagBase = int.Parse(args[3]);
        var output = Path.GetFullPath(args[5]);
        if (Directory.Exists(output) || output.StartsWith(game, StringComparison.OrdinalIgnoreCase))
            throw new IOException("Choose a new output directory outside the game.");
        using var report = JsonDocument.Parse(File.ReadAllText(Path.GetFullPath(args[4])));
        ReleaseCatalog.ValidateArmor(report.RootElement.GetProperty("pieces").EnumerateArray()
            .Select(p => (p.GetProperty("slot").GetInt32(), p.GetProperty("newRow").GetInt32())));
        var lists = Enumerable.Range(0, 4).Select(slot => report.RootElement.GetProperty("pieces").EnumerateArray()
            .Where(p => p.GetProperty("slot").GetInt32() == slot).Select(p => p.GetProperty("name").GetString()!).ToList()).ToArray();
        if (lists.Any(l => l.Count == 0 || l.Count >= 1 << Bits)) throw new ArgumentException("Each slot needs 1.." + ((1 << Bits) - 1) + " pieces");
        System.Runtime.InteropServices.NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly, (name, _, _) =>
            name.StartsWith("oo2core_", StringComparison.Ordinal) ? System.Runtime.InteropServices.NativeLibrary.Load(Path.Combine(game, name)) : IntPtr.Zero);
        Directory.SetCurrentDirectory(game);

        var talk = BND4.Read(Path.Combine(package, "mod", Talk));
        var file = talk.Files.Single(f => f.Name.EndsWith("t615001000.esd"));
        var esd = ESD.Read(file.Bytes);
        var group = esd.StateGroups[GroupId];
        if (group[104].Conditions.Count != 3 || group[101].EntryCommands.Count != 3 || group.ContainsKey(200) || group.ContainsKey(110) || group.ContainsKey(112))
            throw new InvalidDataException("Unexpected garb script (already patched?).");

        var template = group[103];
        byte[] Result(int n) => [0x57, 0x84, 0xA6, ..Int(n)[..^1], 0x95, 0xA1];
        ESD.State Clear(long next) { var s = new ESD.State(); s.EntryCommands.Add(new ESD.CommandCall(1, 110)); s.EntryCommands.Add(new ESD.CommandCall(1, 20)); s.Conditions.Add(new ESD.Condition(next, Int(1))); return s; }
        ESD.State Open(long next) { var s = new ESD.State(); s.EntryCommands.Add(new ESD.CommandCall(1, 76, Int(0))); s.Conditions.Add(new ESD.Condition(next, Int(1))); return s; }
        ESD.State Wait(long next) { var s = Clone(template); s.Conditions.Clear(); s.Conditions.Add(Clone(template.Conditions[0])); s.Conditions[0].TargetState = next; return s; }
        ESD.CommandCall Entry(int slot, int text) => new(1, 149, Int(slot), Int(text), Int(-1), Int(0), Int(0));
        ESD.CommandCall SetFlag(int flag, int value) => new(1, 11, Int(flag), Int(value));
        int Flag(int slot, int bit) => flagBase + slot * 16 + bit;

        group[101].EntryCommands.Insert(2, Entry(3, ArmorText));
        var armorChoice = Clone(group[104].Conditions[1]);
        armorChoice.Evaluator = Result(3); armorChoice.TargetState = 200;
        group[104].Conditions.Insert(2, armorChoice);

        // Remove custom armor two seconds before the native garb preview or the Cosmetics editor opens (see armor-menu).
        int suppress = flagBase + 62;
        byte[] Elapsed(float seconds) => [0x82, 0x67, 0x00, 0x00, 0x00, 0x84, 0xA6, 0x80, .. BitConverter.GetBytes(seconds), 0x94, 0xA1];
        ESD.State Delay(long next) { var d = new ESD.State(); d.EntryCommands.Add(SetFlag(suppress, 1)); d.Conditions.Add(new ESD.Condition(next, Elapsed(2.0f))); return d; }
        group[110] = Delay(2);
        group[111] = Delay(105);
        // The native garb shop crashes for the custom Tarnished (no native garbs), so the runtime raises a marker flag (flagBase + 61)
        // while the Tarnished is the active hero and the shop is skipped then. Other heroes go on to the shop as before.
        byte[] FlagIsSet(int flag) => [0x4F, 0x82, .. BitConverter.GetBytes(flag), 0x85, 0xA6, 0x41, 0x95, 0xA1];
        group[112] = new ESD.State();
        group[112].Conditions.Add(new ESD.Condition(100, FlagIsSet(flagBase + 61)));
        group[112].Conditions.Add(new ESD.Condition(110, Int(1)));
        group[104].Conditions[0].TargetState = 112;
        group[104].Conditions[1].TargetState = 111;
        group[7].EntryCommands.Add(SetFlag(suppress, 0));
        group[100].EntryCommands.Add(SetFlag(suppress, 0));

        var texts = new List<(int Id, string Text)> { (ArmorText, "Tarnished armor"), (ClearText, "Remove all armor"), (NoneText, "None") };
        for (int i = 0; i < 4; i++) texts.Add((SlotText + i, Slots[i]));
        long next = 1000;
        int groupText = GroupText;
        string Short(string s) => s.Length <= 18 ? s : s[..17] + "…";

        // Builds a list (states b..b+4) of the given items and returns its first state. Items are indices into the slot's list.
        long Build(int slot, List<int> items, long back, bool root)
        {
            long b = next; next += 5;
            var entries = new List<(int Text, long Target)>();
            int cap = root ? Branch : LeafSize;
            if (items.Count <= (root ? Branch : LeafSize))
            {
                foreach (var index in items)
                {
                    long choice = next++;
                    var state = new ESD.State();
                    for (int bit = 0; bit < Bits; bit++) state.EntryCommands.Add(SetFlag(Flag(slot, 1 + bit), ((index + 1) >> bit) & 1));
                    state.EntryCommands.Add(SetFlag(Flag(slot, 0), 1));
                    state.Conditions.Add(new ESD.Condition(200, Int(1)));
                    group[choice] = state;
                    entries.Add((PieceText + slot * 1000 + index, choice));
                }
            }
            else
            {
                int size = LeafSize;
                while ((items.Count + size - 1) / size > Branch) size *= Branch;
                for (int start = 0; start < items.Count; start += size)
                {
                    var chunk = items.Skip(start).Take(size).ToList();
                    long child = Build(slot, chunk, b, false);
                    int label = groupText++;
                    texts.Add((label, Short(lists[slot][chunk[0]]) + " ~ " + Short(lists[slot][chunk[^1]])));
                    entries.Add((label, child));
                }
            }
            _ = cap;
            group[b] = Clear(b + 1);
            var list = new ESD.State();
            for (int k = 0; k < entries.Count; k++) list.EntryCommands.Add(Entry(k + 1, entries[k].Text));
            int noneEntry = 0;
            long noneState = 0;
            if (root)
            {
                noneEntry = entries.Count + 1;
                list.EntryCommands.Add(Entry(noneEntry, NoneText));
                noneState = next++;
                var none = new ESD.State();
                for (int bit = 0; bit < Bits; bit++) none.EntryCommands.Add(SetFlag(Flag(slot, 1 + bit), 0));
                none.EntryCommands.Add(SetFlag(Flag(slot, 0), 1));
                none.Conditions.Add(new ESD.Condition(200, Int(1)));
                group[noneState] = none;
            }
            list.EntryCommands.Add(Entry(99, BackText));
            list.Conditions.Add(new ESD.Condition(b + 2, Int(1)));
            group[b + 1] = list;
            group[b + 2] = Open(b + 3);
            group[b + 3] = Wait(b + 4);
            var eval = new ESD.State();
            for (int k = 0; k < entries.Count; k++) eval.Conditions.Add(new ESD.Condition(entries[k].Target, Result(k + 1)));
            if (root) eval.Conditions.Add(new ESD.Condition(noneState, Result(noneEntry)));
            eval.Conditions.Add(new ESD.Condition(back, Int(1)));
            group[b + 4] = eval;
            return b;
        }

        // Armor menu 200..204: Head/Body/Arms/Legs/Clear/Back.
        var roots = new long[4];
        for (int slot = 0; slot < 4; slot++) roots[slot] = Build(slot, Enumerable.Range(0, lists[slot].Count).ToList(), 200, true);
        for (int slot = 0; slot < 4; slot++)
            for (int i = 0; i < lists[slot].Count; i++) texts.Add((PieceText + slot * 1000 + i, lists[slot][i]));
        group[200] = Clear(201);
        group[201] = new ESD.State();
        for (int i = 0; i < 4; i++) group[201].EntryCommands.Add(Entry(i + 1, SlotText + i));
        group[201].EntryCommands.Add(Entry(5, ClearText));
        group[201].EntryCommands.Add(Entry(99, BackText));
        group[201].Conditions.Add(new ESD.Condition(202, Int(1)));
        group[202] = Open(203);
        group[203] = Wait(204);
        group[204] = new ESD.State();
        for (int i = 0; i < 4; i++) group[204].Conditions.Add(new ESD.Condition(roots[i], Result(i + 1)));
        group[204].Conditions.Add(new ESD.Condition(250, Result(5)));
        group[204].Conditions.Add(new ESD.Condition(100, Int(1))); // Back to the main garb choices.

        group[250] = new ESD.State();
        for (int slot = 0; slot < 4; slot++)
        {
            for (int bit = 0; bit < Bits; bit++) group[250].EntryCommands.Add(SetFlag(Flag(slot, 1 + bit), 0));
            group[250].EntryCommands.Add(SetFlag(Flag(slot, 0), 1));
        }
        group[250].Conditions.Add(new ESD.Condition(200, Int(1)));
        file.Bytes = esd.Write();

        var text = BND4.Read(Path.Combine(package, "mod", Text));
        var actions = text.Files.Single(f => f.ID == 33);
        var fmg = FMG.Read(actions.Bytes);
        var used = fmg.Entries.Select(e => e.ID).ToHashSet();
        foreach (var (id, value) in texts)
        {
            if (!used.Add(id)) throw new InvalidDataException("Text ID already used: " + id);
            fmg.Entries.Add(new FMG.Entry(fmg, id, value));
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
        if (back.StateGroups[GroupId].Count != esd.StateGroups[GroupId].Count)
            throw new InvalidDataException("Armor menu states did not survive the ESD round trip.");
        File.WriteAllText(Path.Combine(output, "armor-menu.json"), JsonSerializer.Serialize(new
        {
            kind = "tarnished-armor-menu-tree", flagBase, sets = Array.Empty<object>(), counts = lists.Select(l => l.Count),
            states = group.Count, texts = texts.Count,
            files = new[] { Talk, Text }.Select(p => new { path = p, sha256 = Hash(Path.Combine(output, "mod", p)) })
        }, new JsonSerializerOptions { WriteIndented = true }));
        Console.WriteLine($"Armor menu tree: pieces {string.Join("/", lists.Select(l => l.Count))}, {group.Count} states, {texts.Count} texts");
        return 0;
    }

    private static T Clone<T>(T value) => JsonSerializer.Deserialize<T>(JsonSerializer.Serialize(value, JsonOptions), JsonOptions)!;
    private static byte[] Int(int value) => value is >= -64 and <= 63 ? [(byte)(value + 0x40), 0xA1] : [0x82, .. BitConverter.GetBytes(value), 0xA1];
    private static string Hash(string path) => Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(path))).ToLowerInvariant();
}
