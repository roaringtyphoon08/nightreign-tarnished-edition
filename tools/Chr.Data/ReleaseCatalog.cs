using System.Reflection;
using System.Text.Json;

internal static class ReleaseCatalog
{
    private static int[][] ReadArmor()
    {
        using var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream("Tarnished.ReleaseCatalog")
            ?? throw new InvalidDataException("Release catalog is missing.");
        using var doc = JsonDocument.Parse(stream);
        var root = doc.RootElement;
        if (root.GetProperty("schema_version").GetInt32() != 1 ||
            root.GetProperty("legacy_preset_catalog").GetString() != "armor004-loadout015")
            throw new InvalidDataException("Unsupported release catalog.");
        var slots = root.GetProperty("armor").EnumerateArray().ToArray();
        string[] names = ["head", "body", "arms", "legs"];
        if (slots.Length != names.Length) throw new InvalidDataException("Invalid catalog slots.");
        return slots.Select((slot, index) =>
        {
            if (slot.GetProperty("slot").GetString() != names[index])
                throw new InvalidDataException("Invalid catalog slot order.");
            var entries = slot.GetProperty("entries").EnumerateArray().ToArray();
            if (entries.Length is < 1 or > 1023 || entries.Where((e, i) => e.GetProperty("selection_id").GetInt32() != i + 1).Any())
                throw new InvalidDataException("Invalid catalog selection IDs.");
            var rows = entries.Select(e => e.GetProperty("row_id").GetInt32()).ToArray();
            if (rows.Any(r => r <= 0) || rows.Distinct().Count() != rows.Length)
                throw new InvalidDataException("Invalid catalog rows.");
            return rows;
        }).ToArray();
    }

    public static void ValidateArmor(IEnumerable<(int Slot, int Row)> pieces)
    {
        var all = pieces.ToArray();
        if (all.Any(p => p.Slot is < 0 or > 3)) throw new InvalidDataException("Invalid armor slot.");
        var catalog = ReadArmor();
        for (int slot = 0; slot < 4; slot++)
            if (!all.Where(p => p.Slot == slot).Select(p => p.Row).SequenceEqual(catalog[slot]))
                throw new InvalidDataException("Armor selections differ from the pinned release catalog. Missing, added or reordered content cannot be installed.");
    }

    public static int Test()
    {
        var source = ReadArmor().SelectMany((rows, slot) => rows.Select(row => (Slot: slot, Row: row))).ToArray();
        ValidateArmor(source);
        int checks = 1;
        void Reject(IEnumerable<(int Slot, int Row)> input)
        {
            try { ValidateArmor(input); }
            catch (InvalidDataException) { checks++; return; }
            throw new Exception("Invalid catalog accepted");
        }
        Reject(source.Skip(1));
        Reject(source.Reverse());
        Reject(source.Append((0, 123)));
        Reject(source.Append((4, 123)));
        Reject(source.Append(source[0]));
        Console.WriteLine($"{checks} embedded release catalog checks passed.");
        return 0;
    }
}
