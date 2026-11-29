using System;
using System.Collections;
using System.Collections.Generic;
using System.Reflection;
using HarmonyLib;
using UnityEngine;

namespace Swofty.Overcooked2.Core
{
    internal sealed class ContentEntry
    {
        internal string Id;
        internal string Addon;
        internal string AddonVersion;
        internal string AddonName;
        internal string Name;
        internal string Category;
        internal string Kind;
        internal string Prep;
        internal bool Placeable;
        internal Texture2D Icon;

        internal bool Is(string kind)
        {
            return string.Equals(Kind, kind, StringComparison.OrdinalIgnoreCase);
        }
    }

    internal static class ContentSeam
    {
        private const string ApiType = "Swofty.Overcooked2.Content.Content";
        private const string RuntimeType = "Swofty.Overcooked2.Core.ContentRuntime";

        internal static bool Available
        {
            get { return Api() != null; }
        }

        internal static List<ContentEntry> All()
        {
            List<ContentEntry> list = new List<ContentEntry>();
            Type api = Api();
            if (api == null)
            {
                return list;
            }
            try
            {
                IEnumerable items = R.SGet(api, "All") as IEnumerable;
                if (items == null)
                {
                    return list;
                }
                foreach (object o in items)
                {
                    ContentEntry e = Entry(o);
                    if (e != null)
                    {
                        list.Add(e);
                    }
                }
            }
            catch (Exception e)
            {
                CoreHost.Instance.Log.Warn("level editor: cannot read addon content: " + Events.Describe(e));
            }
            return list;
        }

        internal static ContentEntry Find(string id)
        {
            foreach (ContentEntry e in All())
            {
                if (e.Id == id)
                {
                    return e;
                }
            }
            return null;
        }

        internal static LevelKind Kind(string id)
        {
            ContentEntry e = Find(id);
            if (e == null)
            {
                return null;
            }
            KindLayer layer = e.Is("Pickup") ? KindLayer.Item : KindLayer.Station;
            return new LevelKind(id, layer, e.Name, false);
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
            MethodInfo m = RuntimeMethod("BuildOrder", typeof(string));
            if (m == null)
            {
                return null;
            }
            PrettyJson w = new PrettyJson();
            LevelJson.WriteSpec(w, spec);
            return m.Invoke(null, new object[] { w.ToString() }) as UnityEngine.Object;
        }

        internal static UnityEngine.Object Order(string recipeId)
        {
            MethodInfo m = RuntimeMethod("Order", typeof(string));
            return m == null ? null : m.Invoke(null, new object[] { recipeId }) as UnityEngine.Object;
        }

        internal static bool CanSpawn
        {
            get { return RuntimeMethod("Spawn", typeof(string), typeof(Vector3), typeof(Quaternion)) != null; }
        }

        internal static bool CanBuildOrders
        {
            get { return RuntimeMethod("BuildOrder", typeof(string)) != null; }
        }

        private static Type Api()
        {
            return typeof(Runtime).Assembly.GetType(ApiType);
        }

        private static MethodInfo RuntimeMethod(string name, params Type[] args)
        {
            Type t = typeof(LevelRunner).Assembly.GetType(RuntimeType);
            return t == null ? null : AccessTools.Method(t, name, args);
        }

        private static ContentEntry Entry(object o)
        {
            if (o == null)
            {
                return null;
            }
            ContentEntry e = new ContentEntry();
            e.Id = Str(o, "Id");
            if (string.IsNullOrEmpty(e.Id))
            {
                return null;
            }
            e.Addon = Str(o, "Addon") ?? LevelFile.AddonOf(e.Id);
            e.AddonVersion = Str(o, "AddonVersion");
            e.Name = Str(o, "Name") ?? KitchenFacts.Pretty(e.Id.Substring(e.Id.IndexOf('/') + 1));
            e.Category = Str(o, "Category");
            e.Kind = Str(o, "Kind");
            e.Prep = Str(o, "Prep");
            object placeable = Value(o, "Placeable");
            e.Placeable = placeable is bool && (bool)placeable;
            e.Icon = Value(o, "Icon") as Texture2D;
            foreach (AddonInfo a in Runtime.Addons)
            {
                if (a.Id == e.Addon)
                {
                    e.AddonName = a.Name;
                    if (string.IsNullOrEmpty(e.AddonVersion))
                    {
                        e.AddonVersion = a.Version;
                    }
                }
            }
            if (string.IsNullOrEmpty(e.AddonName))
            {
                e.AddonName = e.Addon;
            }
            return e;
        }

        private static string Str(object o, string name)
        {
            object v = Value(o, name);
            return v == null ? null : v.ToString();
        }

        private static object Value(object o, string name)
        {
            Type t = o.GetType();
            FieldInfo f = AccessTools.Field(t, name);
            if (f != null)
            {
                return f.GetValue(o);
            }
            PropertyInfo p = AccessTools.Property(t, name);
            return p == null ? null : p.GetValue(o, null);
        }
    }
}
