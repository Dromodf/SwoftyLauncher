using System;
using System.Collections.Generic;

namespace Swofty.Overcooked2.Core
{
    internal enum KindLayer
    {
        Station,
        Item,
    }

    internal sealed class LevelKind
    {
        public readonly string Name;
        public readonly KindLayer Layer;
        public readonly string Label;
        public readonly bool NeedsItem;

        public LevelKind(string name, KindLayer layer, string label, bool needsItem)
        {
            Name = name;
            Layer = layer;
            Label = label;
            NeedsItem = needsItem;
        }
    }

    internal static class LevelKinds
    {
        public static readonly LevelKind[] All =
        {
            new LevelKind("counter", KindLayer.Station, "Counter", false),
            new LevelKind("chopping_board", KindLayer.Station, "Chopping board", false),
            new LevelKind("crate", KindLayer.Station, "Crate", true),
            new LevelKind("hob", KindLayer.Station, "Hob", false),
            new LevelKind("oven", KindLayer.Station, "Oven", false),
            new LevelKind("fryer", KindLayer.Station, "Fryer", false),
            new LevelKind("grill", KindLayer.Station, "Grill", false),
            new LevelKind("mixer", KindLayer.Station, "Mixer", false),
            new LevelKind("sink", KindLayer.Station, "Sink", false),
            new LevelKind("plate_return", KindLayer.Station, "Plate return", false),
            new LevelKind("serving", KindLayer.Station, "Serving hatch", false),
            new LevelKind("bin", KindLayer.Station, "Bin", false),
            new LevelKind("pot", KindLayer.Item, "Pot", false),
            new LevelKind("pan", KindLayer.Item, "Frying pan", false),
            new LevelKind("basket", KindLayer.Item, "Fryer basket", false),
            new LevelKind("bowl", KindLayer.Item, "Mixing bowl", false),
            new LevelKind("plate", KindLayer.Item, "Plate", false),
            new LevelKind("extinguisher", KindLayer.Item, "Fire extinguisher", false),
        };

        public static LevelKind Find(string name)
        {
            foreach (LevelKind k in All)
            {
                if (k.Name == name)
                {
                    return k;
                }
            }
            return FindContent(name);
        }

        private static LevelKind FindContent(string name)
        {
            Swofty.Overcooked2.Content.ContentItem item = name == null || name.IndexOf('/') < 0 ? null : Swofty.Overcooked2.Content.Content.Find(name);
            if (item == null || !item.Placeable || item.Kind == Swofty.Overcooked2.Content.ContentKind.Ingredient)
            {
                return null;
            }
            return new LevelKind(name, item.Kind == Swofty.Overcooked2.Content.ContentKind.Pickup ? KindLayer.Item : KindLayer.Station, item.Name, false);
        }
    }

    internal sealed class LevelPlanResult
    {
        public readonly List<LevelRemoval> Removals = new List<LevelRemoval>();
        public readonly List<LevelPlacement> Stations = new List<LevelPlacement>();
        public readonly List<LevelPlacement> Items = new List<LevelPlacement>();
        public readonly List<LevelCell> Chefs = new List<LevelCell>();

        public IEnumerable<string> Describe()
        {
            foreach (LevelRemoval r in Removals)
            {
                yield return "remove " + r.Layer + " " + r.X + "," + r.Z;
            }
            foreach (LevelPlacement p in Stations)
            {
                yield return "station " + Placement(p);
            }
            foreach (LevelPlacement p in Items)
            {
                yield return "item " + Placement(p);
            }
            foreach (LevelCell c in Chefs)
            {
                yield return "chef " + c;
            }
        }

        private static string Placement(LevelPlacement p)
        {
            return p.Kind + (string.IsNullOrEmpty(p.Item) ? string.Empty : ":" + p.Item) + " " + p.X + "," + p.Z + " rot " + p.Rot;
        }
    }

    internal static class LevelPlan
    {
        public const int MaxRecipes = 30;
        public const int MaxChefs = 4;

        public static void Validate(LevelFile level)
        {
            LevelLayout layout = level.Layout;
            if (layout.Place.Count > LevelFile.MaxPlacements)
            {
                throw new FormatException("the layout places " + layout.Place.Count + " objects; the most is " + LevelFile.MaxPlacements);
            }
            HashSet<string> stations = new HashSet<string>();
            HashSet<string> items = new HashSet<string>();
            for (int i = 0; i < layout.Place.Count; i++)
            {
                LevelPlacement p = layout.Place[i];
                string where = "place[" + i + "]";
                if (string.IsNullOrEmpty(p.Kind))
                {
                    throw new FormatException(where + " has no kind");
                }
                LevelKind kind = LevelKinds.Find(p.Kind);
                if (kind == null)
                {
                    throw new FormatException(where + " has an unknown kind \"" + p.Kind + "\"");
                }
                if (p.X == int.MinValue || p.Z == int.MinValue)
                {
                    throw new FormatException(where + " needs whole numbers x and z");
                }
                if (Math.Abs(p.X) > LevelFile.GridLimit || Math.Abs(p.Z) > LevelFile.GridLimit)
                {
                    throw new FormatException(where + " is outside the kitchen grid (|x|, |z| <= " + LevelFile.GridLimit + ")");
                }
                if (p.Rot < 0 || p.Rot >= 360 || p.Rot % 90 != 0)
                {
                    throw new FormatException(where + " has rot " + p.Rot + "; use 0, 90, 180 or 270");
                }
                if (kind.NeedsItem && string.IsNullOrEmpty(p.Item))
                {
                    throw new FormatException(where + " is a " + kind.Name + " with no item");
                }
                if (!kind.NeedsItem && !string.IsNullOrEmpty(p.Item))
                {
                    throw new FormatException(where + " is a " + kind.Name + ", which takes no item");
                }
                string cell = p.X + "," + p.Z;
                HashSet<string> layer = kind.Layer == KindLayer.Station ? stations : items;
                if (!layer.Add(cell))
                {
                    throw new FormatException(where + " puts a second " + (kind.Layer == KindLayer.Station ? "station" : "item") + " on cell " + cell);
                }
            }
            if (layout.Recipes.Count > MaxRecipes)
            {
                throw new FormatException("the layout has " + layout.Recipes.Count + " recipes; the most is " + MaxRecipes);
            }
            if (layout.Chefs.Count > MaxChefs)
            {
                throw new FormatException("the layout has " + layout.Chefs.Count + " chef starts; the most is " + MaxChefs);
            }
        }

        public static LevelPlanResult Build(LevelFile level)
        {
            Validate(level);
            LevelPlanResult plan = new LevelPlanResult();
            HashSet<string> removed = new HashSet<string>();
            foreach (LevelRemoval r in level.Layout.Remove)
            {
                if (removed.Add(r.X + "," + r.Z + "," + r.Layer))
                {
                    plan.Removals.Add(r);
                }
            }
            foreach (LevelPlacement p in level.Layout.Place)
            {
                if (LevelKinds.Find(p.Kind).Layer == KindLayer.Station)
                {
                    plan.Stations.Add(p);
                }
                else
                {
                    plan.Items.Add(p);
                }
            }
            plan.Chefs.AddRange(level.Layout.Chefs);
            return plan;
        }
    }
}
