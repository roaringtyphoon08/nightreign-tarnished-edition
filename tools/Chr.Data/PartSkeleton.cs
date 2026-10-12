using System.Numerics;
using System.Text;
using SoulsFormats;

// Reads and writes the Havok tag-file skeleton stored in a part's anibnd (BD_M_xxxx.anibnd -> 1000000 Skeleton.hkx).
// The skeleton has one hkaSkeleton: parentIndices (int16), bones (name pointer + lock flag, 16 bytes) and referencePose
// (translation, rotation, scale as 3 vec4 = 48 bytes), each its own item, followed by one string item per bone name.
internal sealed class PartSkeleton
{
    public List<string> Names = new();
    public List<short> Parents = new();
    public List<float[]> Poses = new();  // 12 floats: translation xyzw, rotation xyzw, scale xyzw

    // ---- tag file container ------------------------------------------------------------------------------------------
    private sealed class Section
    {
        public string Name = "";
        public uint Flags;
        public byte[] Payload = Array.Empty<byte>();
        public List<Section>? Children;
    }

    private static readonly HashSet<string> Containers = new() { "TAG0", "TYPE", "INDX" };

    private static Section Parse(byte[] b, ref int off)
    {
        uint raw = BitConverter.ToUInt32(new[] { b[off + 3], b[off + 2], b[off + 1], b[off] });
        int size = (int)(raw & 0x3fffffff);
        var s = new Section { Flags = raw >> 30, Name = Encoding.ASCII.GetString(b, off + 4, 4) };
        int end = off + size, body = off + 8;
        if (Containers.Contains(s.Name))
        {
            s.Children = new();
            int p = body;
            while (p < end) s.Children.Add(Parse(b, ref p));
        }
        else s.Payload = b[body..end];
        off = end;
        return s;
    }

    private static void Write(Section s, List<byte> o)
    {
        int start = o.Count;
        o.AddRange(new byte[8]);
        if (s.Children != null) foreach (var c in s.Children) Write(c, o);
        else o.AddRange(s.Payload);
        uint raw = (uint)(o.Count - start) | (s.Flags << 30);
        o[start] = (byte)(raw >> 24); o[start + 1] = (byte)(raw >> 16); o[start + 2] = (byte)(raw >> 8); o[start + 3] = (byte)raw;
        var name = Encoding.ASCII.GetBytes(s.Name);
        for (int i = 0; i < 4; i++) o[start + 4 + i] = name[i];
    }

    private static Section Find(Section s, string name)
    {
        if (s.Name == name) return s;
        if (s.Children != null) foreach (var c in s.Children) { var r = TryFind(c, name); if (r != null) return r; }
        throw new InvalidDataException("Section not found: " + name);
    }

    private static Section? TryFind(Section s, string name)
    {
        if (s.Name == name) return s;
        if (s.Children != null) foreach (var c in s.Children) { var r = TryFind(c, name); if (r != null) return r; }
        return null;
    }

    private record struct Item(uint Flags, uint Offset, uint Count);

    private static (Section Root, byte[] Data, List<Item> Items, byte[] Patch) Open(byte[] hkx)
    {
        int start = FindTagStart(hkx);
        var bytes = hkx[start..];
        int off = 0;
        var root = Parse(bytes, ref off);
        var data = Find(root, "DATA").Payload;
        var itemBytes = Find(root, "ITEM").Payload;
        var items = new List<Item>();
        for (int i = 0; i < itemBytes.Length; i += 12)
            items.Add(new Item(BitConverter.ToUInt32(itemBytes, i), BitConverter.ToUInt32(itemBytes, i + 4), BitConverter.ToUInt32(itemBytes, i + 8)));
        return (root, data, items, Find(root, "PTCH").Payload);
    }

    private static int FindTagStart(byte[] b)
    {
        for (int i = 4; i + 4 <= b.Length; i++)
            if (b[i] == 'T' && b[i + 1] == 'A' && b[i + 2] == 'G' && b[i + 3] == '0') return i - 4;
        throw new InvalidDataException("No Havok tag file found.");
    }

    // ---- read ----------------------------------------------------------------------------------------------------------
    public static PartSkeleton Read(byte[] hkx)
    {
        var (_, data, items, _) = Open(hkx);
        var skeleton = new PartSkeleton();
        // The skeleton object points at the parentIndices (+32), bones (+48) and referencePose (+64) items.
        int obj = ObjectOffset(items, data);
        int parentItem = (int)BitConverter.ToUInt64(data, obj + 32), boneItem = (int)BitConverter.ToUInt64(data, obj + 48), poseItem = (int)BitConverter.ToUInt64(data, obj + 64);
        int n = (int)items[parentItem].Count;
        for (int i = 0; i < n; i++)
        {
            skeleton.Parents.Add(BitConverter.ToInt16(data, (int)items[parentItem].Offset + i * 2));
            int nameItem = (int)BitConverter.ToUInt64(data, (int)items[boneItem].Offset + i * 16);
            int so = (int)items[nameItem].Offset, sc = (int)items[nameItem].Count;
            skeleton.Names.Add(Encoding.ASCII.GetString(data, so, sc - 1));
            var pose = new float[12];
            for (int k = 0; k < 12; k++) pose[k] = BitConverter.ToSingle(data, (int)items[poseItem].Offset + i * 48 + k * 4);
            skeleton.Poses.Add(pose);
        }
        return skeleton;
    }

    // The hkaSkeleton object is the item whose first array pointers reference the three consecutive array items.
    private static int ObjectOffset(List<Item> items, byte[] data)
    {
        for (int i = 0; i < items.Count; i++)
        {
            if (items[i].Count != 1 || items[i].Offset + 152 > data.Length) continue;
            int o = (int)items[i].Offset;
            ulong p = BitConverter.ToUInt64(data, o + 32), b = BitConverter.ToUInt64(data, o + 48), r = BitConverter.ToUInt64(data, o + 64);
            if (p > 0 && p < (ulong)items.Count && b == p + 1 && r == b + 1 && items[(int)p].Count > 8 && items[(int)p].Count == items[(int)b].Count) return o;
        }
        throw new InvalidDataException("hkaSkeleton object not found.");
    }

    // ---- write ---------------------------------------------------------------------------------------------------------
    // Rebuilds the file around this skeleton, reusing the template's type tables and every other object unchanged.
    public byte[] Write(byte[] template)
    {
        int start = FindTagStart(template);
        var (root, data, items, patch) = Open(template);
        int obj = ObjectOffset(items, data);
        int parentItem = (int)BitConverter.ToUInt64(data, obj + 32), boneItem = parentItem + 1, poseItem = parentItem + 2;
        int firstString = poseItem + 1;
        int n = Names.Count;

        var newData = new List<byte>(data[..(int)items[parentItem].Offset]);
        var newItems = items.Take(parentItem).ToList();
        static void Pad(List<byte> l, int a) { while (l.Count % a != 0) l.Add(0); }

        Pad(newData, 16);
        newItems.Add(new Item(items[parentItem].Flags, (uint)newData.Count, (uint)n));
        foreach (var p in Parents) newData.AddRange(BitConverter.GetBytes(p));
        Pad(newData, 16);
        int boneOffset = newData.Count;
        newItems.Add(new Item(items[boneItem].Flags, (uint)newData.Count, (uint)n));
        for (int i = 0; i < n; i++) { newData.AddRange(BitConverter.GetBytes((ulong)(firstString + i))); newData.AddRange(new byte[8]); }
        Pad(newData, 16);
        newItems.Add(new Item(items[poseItem].Flags, (uint)newData.Count, (uint)n));
        foreach (var pose in Poses) foreach (var f in pose) newData.AddRange(BitConverter.GetBytes(f));
        Pad(newData, 16);
        uint stringFlags = items[firstString].Flags;
        for (int i = 0; i < n; i++)
        {
            Pad(newData, 2);
            var text = Encoding.ASCII.GetBytes(Names[i] + "\0");
            newItems.Add(new Item(stringFlags, (uint)newData.Count, (uint)text.Length));
            newData.AddRange(text);
        }
        Pad(newData, 16);

        // Anything after the strings (none in practice) would need a shift; refuse rather than corrupt it.
        var tail = items.Skip(firstString).Count(i => i.Flags != stringFlags);
        if (tail != 0) throw new InvalidDataException("Skeleton template has items after the bone-name strings.");

        // Patches: type-7 pointer slots are the fixed ones (before the bone array) plus one name slot per bone.
        var newPatch = new List<byte>();
        int k = 0;
        while (k < patch.Length)
        {
            uint type = BitConverter.ToUInt32(patch, k), count = BitConverter.ToUInt32(patch, k + 4);
            var offsets = new List<uint>();
            for (int i = 0; i < count; i++) offsets.Add(BitConverter.ToUInt32(patch, k + 8 + i * 4));
            k += 8 + (int)count * 4;
            if (offsets.Any(o => o >= items[boneItem].Offset && o < items[poseItem].Offset))
            {
                var fixedSlots = offsets.Where(o => o < items[boneItem].Offset).ToList();
                offsets = fixedSlots.Concat(Enumerable.Range(0, n).Select(i => (uint)(boneOffset + i * 16))).ToList();
            }
            newPatch.AddRange(BitConverter.GetBytes(type));
            newPatch.AddRange(BitConverter.GetBytes((uint)offsets.Count));
            foreach (var o in offsets) newPatch.AddRange(BitConverter.GetBytes(o));
        }

        var itemBytes = new List<byte>();
        foreach (var it in newItems) { itemBytes.AddRange(BitConverter.GetBytes(it.Flags)); itemBytes.AddRange(BitConverter.GetBytes(it.Offset)); itemBytes.AddRange(BitConverter.GetBytes(it.Count)); }
        Find(root, "DATA").Payload = newData.ToArray();
        Find(root, "ITEM").Payload = itemBytes.ToArray();
        Find(root, "PTCH").Payload = newPatch.ToArray();
        var output = new List<byte>(template[..start]);
        Write(root, output);
        return output.ToArray();
    }

    // ---- build from a FLVER ----------------------------------------------------------------------------------------------
    // A part skeleton holds every bone of the base player skeleton plus the part's own skinned (Bone-flagged) nodes.
    private static bool IsSkeletonNode(FLVER.Node n, HashSet<string> baseNames) =>
        baseNames.Contains(n.Name) || (n.Flags & FLVER.Node.NodeFlags.Bone) != 0;

    private static Matrix4x4 LocalMatrix(FLVER.Node n) =>
        Matrix4x4.CreateScale(n.Scale) * Matrix4x4.CreateRotationX(n.Rotation.X) * Matrix4x4.CreateRotationZ(n.Rotation.Z) *
        Matrix4x4.CreateRotationY(n.Rotation.Y) * Matrix4x4.CreateTranslation(n.Translation);

    // Base bones present in the part keep the base skeleton's parent and pose; the part's own skinned nodes use the FLVER.
    // The result is a depth-first walk from the base root with children sorted by lower-cased name.
    public static PartSkeleton Build(FLVER2 flver, PartSkeleton baseSkeleton)
    {
        int count = flver.Nodes.Count;
        var world = new Matrix4x4[count];
        var done = new bool[count];
        Matrix4x4 WorldOf(int i)
        {
            if (done[i]) return world[i];
            var node = flver.Nodes[i];
            world[i] = LocalMatrix(node) * (node.ParentIndex < 0 ? Matrix4x4.Identity : WorldOf(node.ParentIndex));
            done[i] = true;
            return world[i];
        }
        for (int i = 0; i < count; i++) WorldOf(i);

        var baseIndex = baseSkeleton.Names.Select((n, i) => (n, i)).ToDictionary(x => x.n, x => x.i);
        var included = new Dictionary<string, int>();   // skeleton bone name -> flver node index
        for (int i = 0; i < count; i++)
        {
            var node = flver.Nodes[i];
            if (baseIndex.ContainsKey(node.Name) || (node.Flags & FLVER.Node.NodeFlags.Bone) != 0) included.TryAdd(node.Name, i);
        }
        string root = baseSkeleton.Names[0];
        if (!included.ContainsKey(root)) throw new InvalidDataException("Part has no " + root + " node.");

        // Parent name of an included bone: base bones follow the base hierarchy, the rest follow the FLVER (nearest included ancestor).
        string ParentName(string name)
        {
            if (baseIndex.TryGetValue(name, out int bi))
            {
                int p = baseSkeleton.Parents[bi];
                while (p >= 0 && !included.ContainsKey(baseSkeleton.Names[p])) p = baseSkeleton.Parents[p];
                return p < 0 ? "" : baseSkeleton.Names[p];
            }
            int f = flver.Nodes[included[name]].ParentIndex;
            while (f >= 0 && !included.ContainsKey(flver.Nodes[f].Name)) f = flver.Nodes[f].ParentIndex;
            return f < 0 ? root : flver.Nodes[f].Name;
        }
        var children = new Dictionary<string, List<string>>();
        foreach (var name in included.Keys)
        {
            if (name == root) continue;
            var parent = ParentName(name);
            if (parent == "") parent = root;
            if (!children.TryGetValue(parent, out var list)) children[parent] = list = new();
            list.Add(name);
        }
        var order = new List<string>();
        void Visit(string name)
        {
            order.Add(name);
            if (!children.TryGetValue(name, out var list)) return;
            foreach (var c in list.OrderBy(c => c.ToLowerInvariant(), StringComparer.Ordinal)) Visit(c);
        }
        Visit(root);
        if (order.Count != included.Count) throw new InvalidDataException($"Skeleton hierarchy is not a tree ({order.Count} of {included.Count} bones reachable).");

        var result = new PartSkeleton();
        var indexOf = order.Select((n, i) => (n, i)).ToDictionary(x => x.n, x => x.i);
        foreach (var name in order)
        {
            result.Names.Add(name);
            if (name == root) { result.Parents.Add(-1); result.Poses.Add(baseSkeleton.Poses[baseIndex[name]]); continue; }
            var parent = ParentName(name);
            if (parent == "") parent = root;
            result.Parents.Add((short)indexOf[parent]);
            if (baseIndex.TryGetValue(name, out int bi)) { result.Poses.Add(baseSkeleton.Poses[bi]); continue; }
            int node = included[name], parentNode = included[parent];
            bool direct = flver.Nodes[node].ParentIndex == parentNode;
            if (direct) { result.Poses.Add(PoseOf(flver.Nodes[node])); continue; }
            if (!Matrix4x4.Invert(world[parentNode], out var inverse)) throw new InvalidDataException("Singular bind pose at " + parent);
            result.Poses.Add(PoseFromMatrix(world[node] * inverse));
        }
        return result;
    }

    private static float[] PoseFromMatrix(Matrix4x4 m)
    {
        var sx = new Vector3(m.M11, m.M12, m.M13).Length(); var sy = new Vector3(m.M21, m.M22, m.M23).Length(); var sz = new Vector3(m.M31, m.M32, m.M33).Length();
        var rotation = new Matrix4x4(m.M11 / sx, m.M12 / sx, m.M13 / sx, 0, m.M21 / sy, m.M22 / sy, m.M23 / sy, 0, m.M31 / sz, m.M32 / sz, m.M33 / sz, 0, 0, 0, 0, 1);
        var q = Quaternion.Normalize(Quaternion.CreateFromRotationMatrix(rotation));
        return new[] { m.M41, m.M42, m.M43, 1f, q.X, q.Y, q.Z, q.W, sx, sy, sz, 1f };
    }

    public static bool PoseClose(float[] a, float[] b)
    {
        float dt = MathF.Abs(a[0] - b[0]) + MathF.Abs(a[1] - b[1]) + MathF.Abs(a[2] - b[2]);
        float dq = 1 - MathF.Abs(a[4] * b[4] + a[5] * b[5] + a[6] * b[6] + a[7] * b[7]);
        float ds = MathF.Abs(a[8] - b[8]) + MathF.Abs(a[9] - b[9]) + MathF.Abs(a[10] - b[10]);
        return dt + dq * 10 + ds < 1e-3f;
    }

    // ---- FLVER bridge --------------------------------------------------------------------------------------------------
    // Local transform of a FLVER node as a Havok pose (FLVER local = S * Rx * Rz * Ry * T with row vectors).
    public static float[] PoseOf(FLVER.Node n)
    {
        var rotation = Matrix4x4.CreateRotationX(n.Rotation.X) * Matrix4x4.CreateRotationZ(n.Rotation.Z) * Matrix4x4.CreateRotationY(n.Rotation.Y);
        var q = Quaternion.Normalize(Quaternion.CreateFromRotationMatrix(rotation));
        return new[] { n.Translation.X, n.Translation.Y, n.Translation.Z, 1f, q.X, q.Y, q.Z, q.W, n.Scale.X, n.Scale.Y, n.Scale.Z, 1f };
    }
}

// skel-check <partsbnd.dcx>: read-only comparison of a part's FLVER nodes with the skeleton in its anibnd.
internal static class SkelCheck
{
    public static int Run(string[] args)
    {
        var bnd = BND4.Read(Path.GetFullPath(args[1]));
        var flver = FLVER2.Read(bnd.Files.Single(f => f.Name.EndsWith(".flver")).Bytes);
        var anibnd = bnd.Files.FirstOrDefault(f => f.Name.EndsWith(".anibnd"));
        if (anibnd == null) { Console.WriteLine("part has no anibnd"); return 0; }
        var inner = BND4.Read(anibnd.Bytes);
        var hkx = inner.Files.Single(f => f.Name.EndsWith("Skeleton.hkx", StringComparison.OrdinalIgnoreCase)).Bytes.ToArray();
        var skeleton = PartSkeleton.Read(hkx);
        Console.WriteLine($"flver nodes {flver.Nodes.Count}, skeleton bones {skeleton.Names.Count}");
        if (args.Length > 2)
        {
            // Optional base player skeleton (c0000.anibnd 4000000 Skeleton.hkx): the part skeleton should start with it.
            var baseBnd = BND4.Read(Path.GetFullPath(args[2]));
            var baseSkeleton = PartSkeleton.Read(baseBnd.Files.Single(f => f.Name.EndsWith("Skeleton.hkx", StringComparison.OrdinalIgnoreCase)).Bytes.ToArray());
            int common = 0;
            while (common < baseSkeleton.Names.Count && common < skeleton.Names.Count && baseSkeleton.Names[common] == skeleton.Names[common]) common++;
            Console.WriteLine($"base skeleton bones {baseSkeleton.Names.Count}, common prefix {common}");
            int sameParent = 0, samePose = 0;
            for (int i = 0; i < common; i++)
            {
                if (baseSkeleton.Parents[i] == skeleton.Parents[i]) sameParent++;
                if (baseSkeleton.Poses[i].SequenceEqual(skeleton.Poses[i])) samePose++;
            }
            Console.WriteLine($"prefix bones with the same parent {sameParent}, identical pose {samePose}");
            var flverIndex = flver.Nodes.Select((n, i) => (n.Name, i)).ToDictionary(p => p.Name, p => p.i);
            var extraNames = skeleton.Names.Skip(baseSkeleton.Names.Count).ToList();
            Console.WriteLine($"extra skeleton bones {extraNames.Count}; flver order monotonic: {extraNames.Where(flverIndex.ContainsKey).Select(n => flverIndex[n]).Zip(extraNames.Where(flverIndex.ContainsKey).Select(n => flverIndex[n]).Skip(1), (x, y) => x < y).All(v => v)}");
            foreach (var name in extraNames.Take(8)) Console.WriteLine($"  extra {name} parent {(skeleton.Parents[skeleton.Names.IndexOf(name)] < 0 ? "-" : skeleton.Names[skeleton.Parents[skeleton.Names.IndexOf(name)]])} flver parent {(flverIndex.TryGetValue(name, out var fi) && flver.Nodes[fi].ParentIndex >= 0 ? flver.Nodes[flver.Nodes[fi].ParentIndex].Name : "-")}");
        }
        var byName = flver.Nodes.Select((n, i) => (n, i)).ToDictionary(p => p.n.Name, p => p.i);
        var missing = skeleton.Names.Where(n => !byName.ContainsKey(n)).ToList();
        Console.WriteLine($"skeleton bones not in flver: {missing.Count} {string.Join(",", missing.Take(10))}");
        var inSkeleton = skeleton.Names.ToHashSet();
        var excluded = flver.Nodes.Where(n => !inSkeleton.Contains(n.Name)).ToList();
        Console.WriteLine($"flver nodes not in skeleton: {excluded.Count}");
        foreach (var n in excluded.Take(60)) Console.WriteLine($"  {n.Name} flags {n.Flags}");
        if (args.Length > 3)
        {
            for (int i = 0; i < skeleton.Names.Count; i++)
                Console.WriteLine($"  S{i} {skeleton.Names[i]} <- {(skeleton.Parents[i] < 0 ? "-" : skeleton.Names[skeleton.Parents[i]] + "#" + skeleton.Parents[i])} flverIndex {(byName.TryGetValue(skeleton.Names[i], out var q) ? q : -1)} flverParent {(byName.TryGetValue(skeleton.Names[i], out var q2) && flver.Nodes[q2].ParentIndex >= 0 ? flver.Nodes[flver.Nodes[q2].ParentIndex].Name : "-")} flags {(byName.TryGetValue(skeleton.Names[i], out var q3) ? flver.Nodes[q3].Flags.ToString() : "")}");
        }
        // Same order?
        var flverOrder = flver.Nodes.Where(n => inSkeleton.Contains(n.Name)).Select(n => n.Name).ToList();
        Console.WriteLine("skeleton order equals flver order: " + flverOrder.SequenceEqual(skeleton.Names));
        // Parents and poses.
        int parentMismatch = 0, poseMismatch = 0; float worst = 0; string worstName = "";
        for (int i = 0; i < skeleton.Names.Count; i++)
        {
            if (!byName.TryGetValue(skeleton.Names[i], out int fi)) continue;
            var node = flver.Nodes[fi];
            string expectedParent = node.ParentIndex < 0 ? "" : flver.Nodes[node.ParentIndex].Name;
            string actualParent = skeleton.Parents[i] < 0 ? "" : skeleton.Names[skeleton.Parents[i]];
            if (expectedParent != actualParent) { parentMismatch++; if (parentMismatch <= 5) Console.WriteLine($"  parent differs {skeleton.Names[i]}: flver '{expectedParent}' skeleton '{actualParent}'"); }
            var mine = PartSkeleton.PoseOf(node);
            var theirs = skeleton.Poses[i];
            float dTrans = MathF.Abs(mine[0] - theirs[0]) + MathF.Abs(mine[1] - theirs[1]) + MathF.Abs(mine[2] - theirs[2]);
            float dotQ = MathF.Abs(mine[4] * theirs[4] + mine[5] * theirs[5] + mine[6] * theirs[6] + mine[7] * theirs[7]);
            float dScale = MathF.Abs(mine[8] - theirs[8]) + MathF.Abs(mine[9] - theirs[9]) + MathF.Abs(mine[10] - theirs[10]);
            float err = dTrans + (1 - dotQ) * 10 + dScale;
            if (err > 1e-3f) { poseMismatch++; if (err > worst) { worst = err; worstName = skeleton.Names[i]; } }
        }
        Console.WriteLine($"parent mismatches {parentMismatch}, pose mismatches {poseMismatch} (worst {worst:G4} at {worstName})");
        var baseForBuild = args.Length > 2
            ? PartSkeleton.Read(BND4.Read(Path.GetFullPath(args[2])).Files.Single(f => f.Name.EndsWith("Skeleton.hkx", StringComparison.OrdinalIgnoreCase)).Bytes.ToArray())
            : skeleton;
        var built = PartSkeleton.Build(flver, baseForBuild);
        Console.WriteLine($"generated: {built.Names.Count} bones; names/order equal: {built.Names.SequenceEqual(skeleton.Names)}; parents equal: {built.Parents.SequenceEqual(skeleton.Parents)}");
        Console.WriteLine("  only generated: " + string.Join(", ", built.Names.Except(skeleton.Names).Take(10)));
        Console.WriteLine("  only original: " + string.Join(", ", skeleton.Names.Except(built.Names).Take(10)));
        int shown = 0;
        for (int i = 0; i < Math.Min(built.Names.Count, skeleton.Names.Count) && shown < 12; i++)
            if (built.Names[i] != skeleton.Names[i]) { Console.WriteLine($"  order differs at {i}: generated {built.Names[i]} original {skeleton.Names[i]}"); shown++; }
        var originalParent = skeleton.Names.Select((n, i) => (n, p: skeleton.Parents[i] < 0 ? "-" : skeleton.Names[skeleton.Parents[i]])).ToDictionary(x => x.n, x => x.p);
        shown = 0;
        for (int i = 0; i < built.Names.Count && shown < 12; i++)
        {
            var gp = built.Parents[i] < 0 ? "-" : built.Names[built.Parents[i]];
            if (originalParent.TryGetValue(built.Names[i], out var op) && op != gp) { Console.WriteLine($"  parent differs {built.Names[i]}: generated {gp} original {op}"); shown++; }
        }
        if (built.Names.Count == skeleton.Names.Count)
        {
            float worstPose = 0; string worstBone = ""; int bad = 0;
            for (int i = 0; i < built.Names.Count; i++)
            {
                var m = built.Poses[i]; var t = skeleton.Poses[i];
                float dt = MathF.Abs(m[0] - t[0]) + MathF.Abs(m[1] - t[1]) + MathF.Abs(m[2] - t[2]);
                float dq = 1 - MathF.Abs(m[4] * t[4] + m[5] * t[5] + m[6] * t[6] + m[7] * t[7]);
                float ds = MathF.Abs(m[8] - t[8]) + MathF.Abs(m[9] - t[9]) + MathF.Abs(m[10] - t[10]);
                float e = dt + dq * 10 + ds;
                if (e > 1e-3f) { bad++; if (e > worstPose) { worstPose = e; worstBone = built.Names[i]; } }
            }
            Console.WriteLine($"generated poses off by more than 1e-3: {bad} (worst {worstPose:G4} at {worstBone})");
        }
        if (args.Length > 2)
        {
            var baseSkeleton = PartSkeleton.Read(BND4.Read(Path.GetFullPath(args[2])).Files.Single(f => f.Name.EndsWith("Skeleton.hkx", StringComparison.OrdinalIgnoreCase)).Bytes.ToArray());
            var baseIndex = baseSkeleton.Names.Select((n, i) => (n, i)).ToDictionary(x => x.n, x => x.i);
            int vsBase = 0, vsBaseParent = 0, vsFlver = 0, both = 0, neither = 0, baseCount = 0;
            var neitherNames = new List<string>();
            for (int i = 0; i < skeleton.Names.Count; i++)
            {
                if (!baseIndex.TryGetValue(skeleton.Names[i], out int bi)) continue;
                baseCount++;
                string bp = baseSkeleton.Parents[bi] < 0 ? "-" : baseSkeleton.Names[baseSkeleton.Parents[bi]];
                string sp = skeleton.Parents[i] < 0 ? "-" : skeleton.Names[skeleton.Parents[i]];
                if (bp == sp) vsBaseParent++;
                bool eqBase = PartSkeleton.PoseClose(skeleton.Poses[i], baseSkeleton.Poses[bi]);
                bool eqFlver = byName.TryGetValue(skeleton.Names[i], out int fi) && PartSkeleton.PoseClose(skeleton.Poses[i], PartSkeleton.PoseOf(flver.Nodes[fi]));
                if (eqBase) vsBase++;
                if (eqFlver) vsFlver++;
                if (eqBase && eqFlver) both++;
                if (!eqBase && !eqFlver) { neither++; if (neitherNames.Count < 8) neitherNames.Add(skeleton.Names[i]); }
            }
            Console.WriteLine($"base bones in part skeleton {baseCount}: parent equals base {vsBaseParent}, pose equals base {vsBase}, pose equals flver local {vsFlver}, both {both}, neither {neither} {string.Join(",", neitherNames)}");
        }
        // Round trip.
        var rewritten = skeleton.Write(hkx);
        Console.WriteLine("round trip identical: " + rewritten.AsSpan().SequenceEqual(hkx));
        return 0;
    }
}

