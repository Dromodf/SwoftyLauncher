using System;
using System.Collections.Generic;
using System.Reflection;
using HarmonyLib;
using Swofty.Overcooked2.Content;
using UnityEngine;

namespace Swofty.Overcooked2.Core
{
    using Content = Swofty.Overcooked2.Content.Content;

    internal sealed class ContentEntry
    {
        internal ContentItem Item;
        internal string AddonName;
        internal string Prep;
        internal string Template;

        internal string Id
        {
            get { return Item.Id; }
        }

        internal string Addon
        {
            get { return Item.Addon; }
        }

        internal string AddonVersion
        {
            get { return Item.AddonVersion; }
        }

        internal string Name
        {
            get { return string.IsNullOrEmpty(Item.Name) ? KitchenFacts.Pretty(Item.LocalId) : Item.Name; }
        }

        internal ContentKind Kind
        {
            get { return Item.Kind; }
        }

        internal bool Placeable
        {
            get { return Item.Placeable; }
        }

        internal Texture2D Icon
        {
            get { return Item.Icon; }
        }

        internal string Category
        {
            get { return string.IsNullOrEmpty(Item.Category) || Item.Category == AddonName || Item.Category == Item.Addon ? null : Item.Category; }
        }
    }

    internal static class ContentSeam
    {
        private const string RuntimeType = "Swofty.Overcooked2.Core.ContentRuntime";

        internal static List<ContentEntry> All()
        {
            List<ContentEntry> list = new List<ContentEntry>();
            try
            {
                foreach (ContentItem item in Content.All)
                {
                    list.Add(Entry(item));
                }
            }
            catch (Exception e)
            {
                CoreHost.Instance.Log.Warn("level editor: cannot read addon content: " + Events.Describe(e));
            }
            return list;
        }

        internal static LevelKind Kind(string id)
        {
            ContentItem item = Content.Find(id);
            if (item == null)
            {
                return null;
            }
            KindLayer layer = item.Kind == ContentKind.Pickup ? KindLayer.Item : KindLayer.Station;
            return new LevelKind(id, layer, Entry(item).Name, false);
        }

        internal static GameObject Spawn(string id, Vector3 position, Quaternion rotation)
        {
            MethodInfo m = RuntimeMethod("Spawn", typeof(string), typeof(Vector3), typeof(Quaternion));
            if (m == null)
            {
                return null;
            }
            return m.Invoke(null, new object[] { id, position, rotation }) as GameObject;
        }

        internal static UnityEngine.Object BuildOrder(RecipeSpec spec)
        {
            MethodInfo m = RuntimeMethod("BuildOrder", typeof(RecipeSpec));
            return m == null ? null : m.Invoke(null, new object[] { spec }) as UnityEngine.Object;
        }

        internal static UnityEngine.Object Order(string recipeId)
        {
            ContentItem item = Content.Find(recipeId);
            RecipeSpec spec = item == null ? null : item.Definition as RecipeSpec;
            return spec == null ? null : BuildOrder(spec);
        }

        internal static bool CanSpawn
        {
            get { return RuntimeMethod("Spawn", typeof(string), typeof(Vector3), typeof(Quaternion)) != null; }
        }

        internal static bool CanBuildOrders
        {
            get { return RuntimeMethod("BuildOrder", typeof(RecipeSpec)) != null; }
        }

        private static MethodInfo RuntimeMethod(string name, params Type[] args)
        {
            Type t = typeof(LevelRunner).Assembly.GetType(RuntimeType);
            return t == null ? null : AccessTools.Method(t, name, args);
        }

        private static ContentEntry Entry(ContentItem item)
        {
            ContentEntry e = new ContentEntry();
            e.Item = item;
            e.AddonName = item.Addon;
            foreach (AddonInfo a in Runtime.Addons)
            {
                if (a.Id == item.Addon && !string.IsNullOrEmpty(a.Name))
                {
                    e.AddonName = a.Name;
                }
            }
            StationDefinition station = item.Definition as StationDefinition;
            if (station != null)
            {
                e.Prep = station.Prep;
                e.Template = TemplateKind(station.Base);
            }
            else if (item.Kind == ContentKind.Ingredient)
            {
                e.Template = "crate";
            }
            return e;
        }

        private static string TemplateKind(StationBase b)
        {
            switch (b)
            {
                case StationBase.Board:
                    return "chopping_board";
                case StationBase.Hob:
                    return "hob";
                case StationBase.Oven:
                    return "oven";
                case StationBase.Fryer:
                    return "fryer";
                case StationBase.Mixer:
                    return "mixer";
                default:
                    return "counter";
            }
        }
    }
}
