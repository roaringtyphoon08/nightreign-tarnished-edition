using System.Security.Cryptography;
using System.Numerics;
using System.Text.Json;
using SoulsFormats;

// executor-attachment <game> <native-executor-body> <package> <fresh-output>
// Original conversion: add only Executor's pelvis storage point454 to custom
// body parts. WepAbsorpPosParam570 requests abilityDummyPolyId2454 (body+454).
internal static class ExecutorAttachment
{
    private static bool SameTransform(FLVER.Node a, FLVER.Node b)
    {
        var first = a.ComputeLocalTransform();var second = b.ComputeLocalTransform();
        return new[] { Vector3.Zero, Vector3.UnitX, Vector3.UnitY, Vector3.UnitZ }
            .All(v => Vector3.Distance(Vector3.Transform(v, first), Vector3.Transform(v, second)) < 0.0001f);
    }
    private static bool InRootChain(int count, Func<int, int> parent, Func<int, int> next, int wanted)
    {
        int at = 0;var seen = new HashSet<int>();
        while (at >= 0 && at < count && seen.Add(at) && parent(at) == -1)
        {
            if (at == wanted) return true;
            at = next(at);
        }
        return false;
    }
    private static bool RegisteredOwner(FLVER2 flver, int owner)
    {
        if (owner < 0 || !InRootChain(flver.Nodes.Count, i => flver.Nodes[i].ParentIndex, i => flver.Nodes[i].NextSiblingIndex, owner)) return false;
        foreach (var map in new[] { flver.Skeletons.BaseSkeleton, flver.Skeletons.AllSkeletons })
        {
            int index = map.FindIndex(b => b.NodeIndex == owner);
            if (index < 0 || !InRootChain(map.Count, i => map[i].ParentIndex, i => map[i].NextSiblingIndex, index)) return false;
        }
        return true;
    }
    private static int NameHash(string name)
    {
        uint crc = uint.MaxValue;
        foreach (byte value in System.Text.Encoding.GetEncoding(932).GetBytes(name))
        {
            crc ^= value;
            for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xedb88320u : 0u);
        }
        return unchecked((int)~crc);
    }
    public static int RepairStorage(string[] args)
    {
        var game = Path.GetFullPath(args[1]);
        var package = Path.GetFullPath(args[2]);
        var output = Path.GetFullPath(args[3]);
        if (Directory.Exists(output) || output.StartsWith(game, StringComparison.OrdinalIgnoreCase))
            throw new IOException("Choose a fresh output outside the game.");
        Directory.SetCurrentDirectory(game);
        var parts = Path.Combine(output, "mod", "parts");
        Directory.CreateDirectory(parts);
        var report = new System.Collections.Concurrent.ConcurrentBag<object>();
        var files = Directory.GetFiles(Path.Combine(package, "mod", "parts"), "bd_*.partsbnd.dcx").Order().ToArray();
        var groups = files.GroupBy(f => Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(f)))).ToArray();
        int completed = 0;
        Parallel.ForEach(groups, new ParallelOptions { MaxDegreeOfParallelism = 2 }, group =>
        {
            var binder = BND4.Read(group.First());
            var file = binder.Files.Single(f => f.Name.EndsWith(".flver"));
            var flver = FLVER2.Read(file.Bytes);
            var baseline = flver.Write();
            var changes = new List<(int Index, short Parent, int Hash, string Name, int Replacement)>();
            for (int i = 0; i < flver.Dummies.Count; ++i)
            {
                var d = flver.Dummies[i];
                if (d.ParentBoneIndex < 0 || d.ParentBoneIndex >= flver.Nodes.Count) continue;
                var old = flver.Nodes[d.ParentBoneIndex];
                bool storageOwner = old.Name.StartsWith("BD_Model_Dmy_Storage(", StringComparison.Ordinal) ||
                    old.Name == "BD_\u30d0\u30ea\u30b9\u30bf\u683c\u7d0d\u7528(spine)";
                if (!storageOwner || RegisteredOwner(flver, d.ParentBoneIndex)) continue;
                if (old.ParentIndex != -1) throw new InvalidDataException("Unsupported nested storage owner");
                int replacement = Enumerable.Range(0, flver.Nodes.Count)
                    .OrderBy(n => flver.Nodes[n].Name.Contains("Storage", StringComparison.Ordinal) ? 0 : 1)
                    .FirstOrDefault(n => RegisteredOwner(flver, n) && SameTransform(old, flver.Nodes[n]), -1);
                if (replacement < 0) throw new InvalidDataException("No equivalent registered storage owner: " + group.First());
                changes.Add((i, d.ParentBoneIndex, d.Unk34, old.Name, replacement));
                d.ParentBoneIndex = checked((short)replacement);
                d.Unk34 = NameHash(flver.Nodes[replacement].Name);
            }
            if (changes.Count != 0)
            {
                file.Bytes = flver.Write();
                var check = FLVER2.Read(file.Bytes);
                foreach (var c in changes)
                {
                    var d = check.Dummies[c.Index];
                    if (d.ParentBoneIndex != c.Replacement || !RegisteredOwner(check, d.ParentBoneIndex) ||
                        d.Unk34 != NameHash(check.Nodes[d.ParentBoneIndex].Name))
                        throw new InvalidDataException("Storage owner round trip failed");
                    d.ParentBoneIndex = c.Parent; d.Unk34 = c.Hash;
                }
                if (!check.Write().AsSpan().SequenceEqual(baseline))
                    throw new InvalidDataException("Unrelated geometry, skeleton, attachment or Executor data changed");
                var encoded = binder.Write();
                var verified = BND4.Read(encoded);
                for (int i = 0; i < binder.Files.Count; ++i)
                    if (!verified.Files[i].Bytes.Span.SequenceEqual(binder.Files[i].Bytes.Span))
                        throw new InvalidDataException("Binder round trip failed");
                foreach (var source in group)
                {
                    var name = Path.GetFileName(source);
                    File.WriteAllBytes(Path.Combine(parts, name), encoded);
                    report.Add(new { path = "parts/" + name, sourceSha256 = group.Key.ToLowerInvariant(),
                        sha256 = Convert.ToHexString(SHA256.HashData(encoded)).ToLowerInvariant(),
                        changes = changes.Select(c => new { reference = flver.Dummies[c.Index].ReferenceID,
                            oldOwner = c.Name, owner = flver.Nodes[c.Replacement].Name }) });
                }
            }
            int done = Interlocked.Increment(ref completed);
            if (done % 40 == 0 || done == groups.Length) Console.WriteLine($"Checked {done}/{groups.Length} unique bodies");
        });
        File.WriteAllText(Path.Combine(output, "weapon-storage-verification.json"), JsonSerializer.Serialize(new {
            kind = "weapon-storage-owner-repair", checkedFiles = files.Length, checkedUnique = groups.Length,
            existingContentRoundTripVerified = true, files = report.OrderBy(r => JsonSerializer.Serialize(r)).ToArray()
        }, new JsonSerializerOptions { WriteIndented = true }));
        Console.WriteLine($"Repaired {report.Count} body files; other files unchanged.");
        return 0;
    }
    public static int AuditStorage(string[] args)
    {
        var game = Path.GetFullPath(args[1]);
        var package = Path.GetFullPath(args[2]);
        var output = Path.GetFullPath(args[3]);
        if (File.Exists(output)) throw new IOException("Choose a new audit output");
        Directory.SetCurrentDirectory(game);
        var paths = Directory.GetFiles(Path.Combine(package, "mod", "parts"), "*.partsbnd.dcx")
            .Where(p => new[] { "hd_", "bd_", "am_", "lg_" }.Any(prefix => Path.GetFileName(p).StartsWith(prefix))).Order().ToArray();
        var groups = paths.GroupBy(p => Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(p)))).ToArray();
        var findings = new System.Collections.Concurrent.ConcurrentBag<object>();
        int completed = 0;
        Parallel.ForEach(groups, new ParallelOptions { MaxDegreeOfParallelism = 2 }, group =>
        {
            var bnd = BND4.Read(group.First());
            var flver = FLVER2.Read(bnd.Files.Single(f => f.Name.EndsWith(".flver")).Bytes);
            foreach (var d in flver.Dummies)
            {
                if (d.FollowAttachBone && d.AttachBoneIndex >= 0 && d.AttachBoneIndex < flver.Nodes.Count &&
                    flver.Nodes[d.AttachBoneIndex].Flags == FLVER.Node.NodeFlags.Disabled)
                    findings.Add(new { paths = group.Select(Path.GetFileName).ToArray(), reference = d.ReferenceID,
                        owner = flver.Nodes[d.AttachBoneIndex].Name, issue = "disabled-follow-bone" });
                if (d.ParentBoneIndex < 0) continue;
                if (d.ParentBoneIndex >= flver.Nodes.Count) throw new InvalidDataException("Invalid attachment owner index");
                var node = flver.Nodes[d.ParentBoneIndex];
                if (node.ParentIndex != -1 || RegisteredOwner(flver, d.ParentBoneIndex)) continue;
                findings.Add(new { paths = group.Select(Path.GetFileName).ToArray(), reference = d.ReferenceID,
                    owner = node.Name, storage = node.Name.Contains("Storage", StringComparison.Ordinal),
                    baseIndex = flver.Skeletons.BaseSkeleton.FindIndex(b => b.NodeIndex == d.ParentBoneIndex),
                    allIndex = flver.Skeletons.AllSkeletons.FindIndex(b => b.NodeIndex == d.ParentBoneIndex) });
            }
            int done = Interlocked.Increment(ref completed);
            if (done % 100 == 0 || done == groups.Length) Console.WriteLine($"Audited {done}/{groups.Length} unique armor files");
        });
        File.WriteAllText(output, JsonSerializer.Serialize(new { checkedFiles = paths.Length, checkedUnique = groups.Length,
            findings = findings.ToArray() }, new JsonSerializerOptions { WriteIndented = true }));
        Console.WriteLine($"Armor root attachment audit: {findings.Count} findings.");
        return 0;
    }
    public static int RepairInactive(string[] args)
    {
        var game = Path.GetFullPath(args[1]); var templatePath = Path.GetFullPath(args[2]);
        var package = Path.GetFullPath(args[3]); var output = Path.GetFullPath(args[4]);
        if (Directory.Exists(output) || output.StartsWith(game, StringComparison.OrdinalIgnoreCase)) throw new IOException("Choose fresh output outside game");
        Directory.SetCurrentDirectory(game);
        var template = FLVER2.Read(BND4.Read(templatePath).Files.Single(f => f.Name.EndsWith(".flver")).Bytes);
        var parts = Path.Combine(output, "mod", "parts"); Directory.CreateDirectory(parts);
        var paths = Directory.GetFiles(Path.Combine(package, "mod", "parts"), "bd_*.partsbnd.dcx");
        var groups = paths.GroupBy(p => Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(p)))).ToArray();
        var report = new System.Collections.Concurrent.ConcurrentBag<object>(); int completed = 0;
        Parallel.ForEach(groups, new ParallelOptions { MaxDegreeOfParallelism = 2 }, group =>
        {
            var binder = BND4.Read(group.First()); var file = binder.Files.Single(f => f.Name.EndsWith(".flver"));
            var flver = FLVER2.Read(file.Bytes); var baseline = flver.Write();
            var edits = new List<(int Index, short Old, int New)>();
            for (int i = 0; i < flver.Dummies.Count; ++i)
            {
                var d = flver.Dummies[i];
                if (!d.FollowAttachBone || d.AttachBoneIndex < 0 || d.AttachBoneIndex >= flver.Nodes.Count) continue;
                var old = flver.Nodes[d.AttachBoneIndex];
                if (old.Flags != FLVER.Node.NodeFlags.Disabled) continue;
                // Follow the native attachment hierarchy, not the imported placeholder's
                // detached FLVER parent. Preserve model-space dummy coordinates.
                int ancestor = template.Nodes.FindIndex(n => n.Name == old.Name);
                if (ancestor < 0) throw new InvalidDataException("Unknown inactive attachment: " + old.Name);
                int replacement = -1; var seen = new HashSet<int>();
                while (ancestor >= 0 && seen.Add(ancestor))
                {
                    ancestor = template.Nodes[ancestor].ParentIndex;
                    if (ancestor < 0) break;
                    replacement = flver.Nodes.FindIndex(n => n.Name == template.Nodes[ancestor].Name && n.Flags.HasFlag(FLVER.Node.NodeFlags.Bone));
                    if (replacement >= 0) break;
                }
                if (replacement < 0) throw new InvalidDataException("No active ancestor for " + old.Name);
                edits.Add((i, d.AttachBoneIndex, replacement)); d.AttachBoneIndex = checked((short)replacement);
            }
            if (edits.Count != 0)
            {
                file.Bytes = flver.Write(); var check = FLVER2.Read(file.Bytes);
                foreach (var edit in edits)
                {
                    if (check.Dummies[edit.Index].AttachBoneIndex != edit.New) throw new InvalidDataException("Attachment round trip failed");
                    check.Dummies[edit.Index].AttachBoneIndex = edit.Old;
                }
                if (!check.Write().AsSpan().SequenceEqual(baseline)) throw new InvalidDataException("Unrelated armor content changed");
                var encoded = binder.Write(); var decoded = BND4.Read(encoded);
                for (int i = 0; i < binder.Files.Count; ++i) if (!decoded.Files[i].Bytes.Span.SequenceEqual(binder.Files[i].Bytes.Span)) throw new InvalidDataException("Binder round trip failed");
                foreach (var source in group)
                {
                    var name = Path.GetFileName(source); File.WriteAllBytes(Path.Combine(parts, name), encoded);
                    report.Add(new { path = "parts/" + name, sourceSha256 = group.Key.ToLowerInvariant(), sha256 = Convert.ToHexString(SHA256.HashData(encoded)).ToLowerInvariant(),
                        edits = edits.Select(e => new { reference = flver.Dummies[e.Index].ReferenceID, oldBone = flver.Nodes[e.Old].Name, newBone = flver.Nodes[e.New].Name }) });
                }
            }
            int done = Interlocked.Increment(ref completed); if (done % 60 == 0 || done == groups.Length) Console.WriteLine($"Checked {done}/{groups.Length} bodies");
        });
        File.WriteAllText(Path.Combine(output, "inactive-attachment-verification.json"), JsonSerializer.Serialize(new { checkedFiles = paths.Length,
            existingContentRoundTripVerified = true, files = report.ToArray() }, new JsonSerializerOptions { WriteIndented = true }));
        Console.WriteLine($"Repaired inactive attachment bones in {report.Count} files"); return 0;
    }
    public static int Run(string[] args)
    {
        var game = Path.GetFullPath(args[1]);
        var templatePath = Path.GetFullPath(args[2]);
        var package = Path.GetFullPath(args[3]);
        var output = Path.GetFullPath(args[4]);
        if (Directory.Exists(output) || output.StartsWith(game, StringComparison.OrdinalIgnoreCase)) throw new IOException("Choose a fresh output outside the game.");
        Directory.SetCurrentDirectory(game);
        var template = FLVER2.Read(BND4.Read(templatePath).Files.Single(f => f.Name.EndsWith(".flver")).Bytes);
        var original = template.Dummies.Single(d => d.ReferenceID == 454);
        if (template.Nodes[original.AttachBoneIndex].Name != "Pelvis" || template.Nodes[original.ParentBoneIndex].Name != "BD_Model_Dmy_Storage(Pelvis)454") throw new InvalidDataException("Executor hip attachment differs.");
        var parts = Path.Combine(output, "mod", "parts");Directory.CreateDirectory(parts);
        var files = Directory.GetFiles(Path.Combine(package, "mod", "parts"), "bd_*.partsbnd.dcx").Order().ToArray();
        var groups = files.GroupBy(f => Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(f)))).ToArray();
        var report = new System.Collections.Concurrent.ConcurrentBag<object>();int completed = 0;
        Parallel.ForEach(groups, new ParallelOptions { MaxDegreeOfParallelism = 2 }, group =>
        {
            var binder = BND4.Read(group.First());
            var file = binder.Files.Single(f => f.Name.EndsWith(".flver"));
            var flver = FLVER2.Read(file.Bytes);
            if (flver.Dummies.Any(d => d.ReferenceID == 454)) throw new InvalidDataException("Unexpected existing454: " + group.First());
            if (flver.Header.Unk68 == 5) throw new NotSupportedException("Unsupported GX writer variant5");
            var baseline = flver.Write();int nodeCount = flver.Nodes.Count, dummyCount = flver.Dummies.Count;
            // Some imported armor has an orphan common pelvis owner. Reuse
            // only an owner already registered in all three active hierarchies.
            var sourceOwner = template.Nodes[original.ParentBoneIndex];
            int Priority(int i) => flver.Nodes[i].Name == "BD_Model_Dmy_Storage(Pelvis)" ? 0 :
                flver.Nodes[i].Name == "BD_Model_Dmy_ArrowStorage(pelvis)" ? 1 :
                flver.Nodes[i].Name == "BD_Model_Dmy_Storage(Spine)" ? 2 :
                flver.Nodes[i].Flags == sourceOwner.Flags ? 3 : 4;
            int owner = Enumerable.Range(0, nodeCount).OrderBy(Priority)
                .FirstOrDefault(index => RegisteredOwner(flver, index) &&
                    flver.Nodes[index].ParentIndex == sourceOwner.ParentIndex && SameTransform(flver.Nodes[index], sourceOwner), -1);
            int pelvis = flver.Nodes.FindIndex(n => n.Name == "Pelvis");
            if (owner < 0 || pelvis < 0) throw new InvalidDataException("Missing registered equivalent pelvis binding: " + group.First());
            var targetOwner = flver.Nodes[owner];
            var sourcePelvis = template.Nodes[original.AttachBoneIndex];
            var targetPelvis = flver.Nodes[pelvis];
            if (!SameTransform(targetPelvis, sourcePelvis)) throw new InvalidDataException("Existing pelvis coordinate system differs: " + group.First());
            // The native dummy producer indexes bind matrices, not node flags or
            // names. Identity root meshes provide the same initialized matrix
            // for armor lacking any registered storage owner. Keep the owner
            // name hash consistent even though it is not used by that producer.
            int ownerHash = NameHash(targetOwner.Name);
            var existing = flver.Dummies.Where(d => d.ParentBoneIndex == owner).ToArray();
            if (existing.Any(d => d.Unk34 != ownerHash)) throw new InvalidDataException("Existing owner hash differs: " + targetOwner.Name);
            flver.Dummies.Add(new FLVER.Dummy(original) { ParentBoneIndex = (short)owner, AttachBoneIndex = (short)pelvis, Unk34 = ownerHash });
            file.Bytes = flver.Write();var check = FLVER2.Read(file.Bytes);
            var added = check.Dummies.Single(d => d.ReferenceID == 454);
            if (!RegisteredOwner(check, added.ParentBoneIndex)) throw new InvalidDataException("Decoded owner is not registered");
            if (added.ParentBoneIndex != owner || added.AttachBoneIndex != pelvis || added.Unk34 != ownerHash || added.Unk30 != original.Unk30 || added.FollowAttachBone != original.FollowAttachBone || added.UseUpwardVector != original.UseUpwardVector || added.Position != original.Position || added.Forward != original.Forward || added.Upward != original.Upward) throw new InvalidDataException("Hip round trip differs");
            // Removing just the new dummy must recover the entire original rig,
            // including every node, skeleton map, mesh and existing attachment.
            check.Dummies.RemoveAt(dummyCount);
            if (!check.Write().AsSpan().SequenceEqual(baseline)) throw new InvalidDataException("Existing FLVER content changed");
            var encoded = binder.Write();var verified = BND4.Read(encoded);
            for (int i = 0; i < binder.Files.Count; ++i) if (!verified.Files[i].Bytes.Span.SequenceEqual(binder.Files[i].Bytes.Span)) throw new InvalidDataException("Binder round trip differs");
            string hash = Convert.ToHexString(SHA256.HashData(encoded)).ToLowerInvariant();
            foreach (var source in group) {var name = Path.GetFileName(source);File.WriteAllBytes(Path.Combine(parts, name), encoded);report.Add(new { path = "parts/" + name, sourceSha256 = group.Key.ToLowerInvariant(), sha256 = hash, addedNodes = flver.Nodes.Count - nodeCount, originalDummies = dummyCount, owner = targetOwner.Name, ownerIndex = owner });}
            int done = Interlocked.Increment(ref completed);if (done % 20 == 0 || done == groups.Length) Console.WriteLine($"Verified {done}/{groups.Length} unique bodies");
        });
        File.WriteAllText(Path.Combine(output, "executor-attachment-verification.json"), JsonSerializer.Serialize(new { kind = "executor-hip-attachment", templateSha256 = Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(templatePath))).ToLowerInvariant(), abilityDummyPolyId = 2454, referenceId = 454, files = report.ToArray(), existingContentRoundTripVerified = true }, new JsonSerializerOptions { WriteIndented = true }));
        Console.WriteLine($"Added verified pelvis attachment to {files.Length} body parts ({groups.Length} unique).");return 0;
    }
}
