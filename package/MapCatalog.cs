using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text.RegularExpressions;

internal sealed class MapChoice {
    internal readonly string Path;
    internal readonly string Name;
    internal readonly string Category;
    internal MapChoice(string path, string name, string category) {
        Path = path;
        Name = name;
        Category = category;
    }
    public override string ToString() { return Name; }
}

internal static class MapCatalog {
    private static readonly Regex PathPattern = new Regex(@"^(?:[a-z0-9_][a-z0-9_-]*/)+[a-z0-9_][a-z0-9_-]*$", RegexOptions.IgnoreCase);
    private static readonly Regex Declarations = new Regex(@"\bmapDef\s+""?([^\s""{]+)""?\s*\{([^}]*)\}", RegexOptions.IgnoreCase);
    private static readonly Regex Name = new Regex(@"^\s*""name""\s+""([^""]*)""", RegexOptions.Multiline | RegexOptions.IgnoreCase);
    private static readonly Regex Strings = new Regex(@"^\s*""(#str_\d+)""\s+""([^""]*)""", RegexOptions.Multiline | RegexOptions.IgnoreCase);
    private static string EntryText(ZipArchiveEntry entry) {
        using (var reader = new StreamReader(entry.Open())) return reader.ReadToEnd();
    }
    private static string MapPath(string name, string extension) {
        if (!name.StartsWith("maps/", StringComparison.OrdinalIgnoreCase) || !name.EndsWith(extension, StringComparison.OrdinalIgnoreCase)) return null;
        string path = name.Substring(5, name.Length - 5 - extension.Length).ToLowerInvariant();
        return PathPattern.IsMatch(path) ? path : null;
    }
    private static void ReadDeclarations(string text, bool baseCampaign, List<string> order, IDictionary<string,string> names) {
        foreach (Match declaration in Declarations.Matches(text)) {
            string path = declaration.Groups[1].Value.ToLowerInvariant();
            if (!PathPattern.IsMatch(path)) continue;
            if (baseCampaign && path.StartsWith("game/") && !path.StartsWith("game/mp/") && !order.Contains(path)) order.Add(path);
            Match name = Name.Match(declaration.Groups[2].Value);
            if (name.Success) names[path] = name.Groups[1].Value;
        }
    }
    private static void ReadStrings(string text, IDictionary<string,string> strings) {
        foreach (Match line in Strings.Matches(text)) strings[line.Groups[1].Value] = line.Groups[2].Value;
    }
    internal static IList<MapChoice> Scan(string gameRoot) {
        var order = new List<string>();
        var names = new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase);
        var localized = new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase);
        var geometry = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var compiled = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (string folder in new[] {"base", "Doom3Reprisal"}) {
            string directory = System.IO.Path.Combine(gameRoot, folder);
            if (!Directory.Exists(directory)) continue;
            foreach (string archive in Directory.GetFiles(directory, "*.pk4").OrderBy(p => p, StringComparer.OrdinalIgnoreCase)) {
                using (var zip = ZipFile.OpenRead(archive)) {
                    foreach (var entry in zip.Entries) {
                        string path = MapPath(entry.FullName, ".map");
                        if (path != null) { geometry.Add(path); continue; }
                        path = MapPath(entry.FullName, ".proc");
                        if (path != null) { compiled.Add(path); continue; }
                        string file = entry.FullName.ToLowerInvariant();
                        if (file.StartsWith("strings/english") && file.EndsWith(".lang"))
                            ReadStrings(EntryText(entry), localized);
                        if (file.StartsWith("def/") && file.EndsWith(".def"))
                            ReadDeclarations(EntryText(entry), folder == "base" && file == "def/maps.def", order, names);
                    }
                }
            }
            string maps = System.IO.Path.Combine(directory, "maps");
            if (Directory.Exists(maps)) {
                foreach (string file in Directory.EnumerateFiles(maps, "*", SearchOption.AllDirectories)) {
                    string relative = file.Substring(directory.Length + 1).Replace('\\', '/');
                    string path = MapPath(relative, ".map");
                    if (path != null) geometry.Add(path);
                    path = MapPath(relative, ".proc");
                    if (path != null) compiled.Add(path);
                }
            }
            string defs = System.IO.Path.Combine(directory, "def");
            if (Directory.Exists(defs))
                foreach (string file in Directory.EnumerateFiles(defs, "*.def"))
                    ReadDeclarations(File.ReadAllText(file), folder == "base" && System.IO.Path.GetFileName(file).Equals("maps.def", StringComparison.OrdinalIgnoreCase), order, names);
        }
        geometry.IntersectWith(compiled);
        var result = new List<MapChoice>();
        int number = 0;
        foreach (string path in order.Concat(geometry.OrderBy(p => p)).Distinct()) {
            if (!geometry.Contains(path)) continue;
            bool campaign = order.Contains(path);
            string label;
            if (!names.TryGetValue(path, out label)) label = "";
            if (label.StartsWith("#str_", StringComparison.OrdinalIgnoreCase)) {
                string translated;
                label = localized.TryGetValue(label, out translated) ? translated : "";
            }
            if (String.IsNullOrWhiteSpace(label)) label = System.IO.Path.GetFileName(path).Replace('_', ' ');
            // The game gives both visits of Mars City the same title.
            if (path == "game/mars_city2") label += " – návrat";
            string category = campaign ? "Kampaň" : (path.StartsWith("mp/") || path.StartsWith("game/mp/")) ? "Multiplayer" : "Speciální a testovací";
            string prefix = campaign ? (++number).ToString("00") + ". " : category == "Multiplayer" ? "MP · " : "Test · ";
            result.Add(new MapChoice(path, prefix + label + " (" + System.IO.Path.GetFileName(path) + ")", category));
        }
        return result;
    }
}
