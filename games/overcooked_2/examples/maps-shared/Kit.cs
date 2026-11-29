using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Reflection;
using System.Text;
using HarmonyLib;
using Swofty.Overcooked2;
using UnityEngine;
using UnityEngine.SceneManagement;
using Object = UnityEngine.Object;

namespace Swofty.Maps
{
    internal static class G
    {
        private static readonly Dictionary<string, Type> types = new Dictionary<string, Type>();

        internal static Type T(string name)
        {
            Type t;
            if (!types.TryGetValue(name, out t))
            {
                t = AccessTools.TypeByName(name);
                types[name] = t;
            }
            return t;
        }

        internal static object Get(object o, string member)
        {
            if (o == null)
            {
                return null;
            }
            return Traverse.Create(o).Field(member).FieldExists()
                ? Traverse.Create(o).Field(member).GetValue()
                : Traverse.Create(o).Property(member).GetValue();
        }

        internal static void Set(object o, string field, object value)
        {
            Traverse.Create(o).Field(field).SetValue(value);
        }

        internal static object Call(object o, string method, params object[] args)
        {
            MethodInfo m = AccessTools.Method(o.GetType(), method);
            return m == null ? null : m.Invoke(o, args);
        }

        internal static object SCall(Type t, string method, params object[] args)
        {
            MethodInfo m = AccessTools.Method(t, method);
            return m == null ? null : m.Invoke(null, args);
        }

        internal static int Hash(string s)
        {
            unchecked
            {
                uint h = 2166136261;
                foreach (char c in s ?? string.Empty)
                {
                    h = (h ^ c) * 16777619;
                }
                return (int)(h & 0x7fffffff);
            }
        }
    }

    internal sealed class Rng
    {
        private uint state;

        internal Rng(int seed)
        {
            state = (uint)seed * 2654435761u + 0x9e3779b9u;
            if (state == 0)
            {
                state = 1;
            }
        }

        internal int Next(int max)
        {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            return (int)(state % (uint)max);
        }

        internal float Value()
        {
            return Next(100000) / 100000f;
        }
    }

    internal struct Cell
    {
        internal int X;
        internal int Z;

        internal Cell(int x, int z)
        {
            X = x;
            Z = z;
        }

        public override string ToString()
        {
            return X + "," + Z;
        }
    }

    internal static class Kitchen
    {
        private static Component flow;
        private static float timeLimit = -1f;

        internal static void Reset()
        {
            flow = null;
            timeLimit = -1f;
        }

        internal static Component Grid
        {
            get
            {
                Type gm = G.T("GridManager");
                if (gm == null)
                {
                    return null;
                }
                int n = (int)G.SCall(gm, "GetActiveCount");
                return n > 0 ? G.SCall(gm, "GetActive", 0) as Component : null;
            }
        }

        internal static Cell CellOf(Vector3 pos)
        {
            object index = G.Call(Grid, "GetUnclampedGridLocationFromPos", pos);
            return new Cell((int)G.Get(index, "X"), (int)G.Get(index, "Z"));
        }

        internal static Vector3 PosOf(Cell c, float y)
        {
            object index = Activator.CreateInstance(G.T("GridIndex"), new object[] { c.X, 0, c.Z });
            Vector3 p = (Vector3)G.Call(Grid, "GetPosFromGridLocation", index);
            return new Vector3(p.x, y, p.z);
        }

        internal static Vector3 CellSize
        {
            get
            {
                Vector3 a = PosOf(new Cell(0, 0), 0f);
                Vector3 b = PosOf(new Cell(1, 1), 0f);
                return new Vector3(Mathf.Abs(b.x - a.x), 0f, Mathf.Abs(b.z - a.z));
            }
        }

        internal static GameObject Occupant(Cell c)
        {
            object index = Activator.CreateInstance(G.T("GridIndex"), new object[] { c.X, 0, c.Z });
            return G.Call(Grid, "GetGridOccupant", index) as GameObject;
        }

        internal static List<GameObject> Stations()
        {
            List<GameObject> list = new List<GameObject>();
            Type sgl = G.T("StaticGridLocation");
            if (sgl == null)
            {
                return list;
            }
            Component grid = Grid;
            foreach (Object o in Object.FindObjectsOfType(sgl))
            {
                Component c = (Component)o;
                if (c.gameObject.activeInHierarchy && G.Get(c, "m_gridManager") as Component == grid)
                {
                    list.Add(c.gameObject);
                }
            }
            list.Sort(CompareCells);
            return list;
        }

        private static int CompareCells(GameObject a, GameObject b)
        {
            Cell ca = Registered(a);
            Cell cb = Registered(b);
            int d = ca.Z.CompareTo(cb.Z);
            if (d == 0)
            {
                d = ca.X.CompareTo(cb.X);
            }
            return d != 0 ? d : string.CompareOrdinal(a.name, b.name);
        }

        internal static Cell Registered(GameObject station)
        {
            Component sgl = station.GetComponent(G.T("StaticGridLocation"));
            object index = G.Get(sgl, "m_gridIndex");
            return index == null ? CellOf(station.transform.position) : new Cell((int)G.Get(index, "X"), (int)G.Get(index, "Z"));
        }

        internal static void Leave(GameObject station)
        {
            Component sgl = station.GetComponent(G.T("StaticGridLocation"));
            if (sgl == null)
            {
                return;
            }
            Component grid = G.Get(sgl, "m_gridManager") as Component;
            object index = G.Get(sgl, "m_gridIndex");
            if (grid != null && index != null && G.Call(grid, "GetGridOccupant", index) as GameObject == station)
            {
                G.Call(grid, "DeoccupyGrid", index);
            }
        }

        internal static void Enter(GameObject station, Cell c)
        {
            Component sgl = station.GetComponent(G.T("StaticGridLocation"));
            if (sgl == null)
            {
                return;
            }
            Component grid = G.Get(sgl, "m_gridManager") as Component;
            object index = Activator.CreateInstance(G.T("GridIndex"), new object[] { c.X, 0, c.Z });
            G.Set(sgl, "m_gridIndex", index);
            if (grid != null)
            {
                G.Call(grid, "OccupyGrid", station, index);
            }
        }

        internal static bool Movable(GameObject go)
        {
            foreach (Renderer r in go.GetComponentsInChildren<Renderer>(true))
            {
                if (r.enabled && r.isPartOfStaticBatch)
                {
                    return false;
                }
            }
            return true;
        }

        internal static Component Flow
        {
            get
            {
                if (flow == null)
                {
                    Type t = G.T("ClientKitchenFlowControllerBase");
                    flow = t == null ? null : Object.FindObjectOfType(t) as Component;
                }
                return flow;
            }
        }

        internal static float RoundTime
        {
            get
            {
                object timer = G.Get(Flow, "RoundTimer");
                return timer == null ? 0f : (float)G.Get(timer, "TimeElapsed");
            }
        }

        internal static float TimeLimit
        {
            get
            {
                if (timeLimit < 0f)
                {
                    Type gu = G.T("GameUtils");
                    object config = gu == null ? null : G.SCall(gu, "GetLevelConfig");
                    MethodInfo m = config == null ? null : AccessTools.Method(config.GetType(), "GetTimeLimit");
                    timeLimit = m == null ? 180f : (float)m.Invoke(config, null);
                }
                return timeLimit;
            }
        }

        internal static List<Transform> Chefs()
        {
            List<Transform> list = new List<Transform>();
            Type pc = G.T("PlayerControls");
            if (pc == null)
            {
                return list;
            }
            foreach (Object o in Object.FindObjectsOfType(pc))
            {
                Component c = (Component)o;
                if (c.gameObject.activeInHierarchy)
                {
                    list.Add(c.transform);
                }
            }
            return list;
        }

        internal static Camera Camera
        {
            get
            {
                Camera best = null;
                foreach (Camera c in Camera.allCameras)
                {
                    if (!c.enabled || c.targetTexture != null || (c.cullingMask & 1) == 0 || c.orthographic)
                    {
                        continue;
                    }
                    if (best == null || c.depth < best.depth)
                    {
                        best = c;
                    }
                }
                return best ?? Camera.main;
            }
        }

        internal static Bounds StationBounds(List<GameObject> stations)
        {
            Bounds b = new Bounds();
            bool first = true;
            foreach (GameObject s in stations)
            {
                if (first)
                {
                    b = new Bounds(s.transform.position, Vector3.zero);
                    first = false;
                }
                else
                {
                    b.Encapsulate(s.transform.position);
                }
            }
            return b;
        }
    }

    internal static class LevelPicks
    {
        internal static bool Picks(string addonId, LevelInfo level, string dataDirectory)
        {
            if (level == null)
            {
                return false;
            }
            PropertyInfo p = typeof(LevelInfo).GetProperty("Addons");
            if (p != null)
            {
                System.Collections.IEnumerable ids = p.GetValue(level, null) as System.Collections.IEnumerable;
                if (ids != null)
                {
                    foreach (object o in ids)
                    {
                        string id = o as string ?? G.Get(o, "Id") as string;
                        if (id == addonId)
                        {
                            return true;
                        }
                    }
                    return false;
                }
            }
            Type custom = G.T("Swofty.Overcooked2.Core.CustomLevels");
            object current = custom == null ? null : Traverse.Create(custom).Property("Current").GetValue();
            if (current != null && G.Get(current, "Id") as string == level.Id)
            {
                System.Collections.IEnumerable picked = G.Get(current, "Addons") as System.Collections.IEnumerable;
                if (picked != null)
                {
                    foreach (object o in picked)
                    {
                        if (G.Get(o, "Id") as string == addonId)
                        {
                            return true;
                        }
                    }
                    return false;
                }
            }
            string levels = Path.Combine(Path.Combine(Path.Combine(dataDirectory, ".."), ".."), "levels");
            foreach (string sub in new[] { "mine", "downloaded" })
            {
                string file = Path.Combine(Path.Combine(Path.Combine(levels, sub), level.Id), "level.json");
                if (File.Exists(file) && File.ReadAllText(file).Contains("\"" + addonId + "\""))
                {
                    return true;
                }
            }
            return false;
        }
    }

    internal static class Assets
    {
        private static Shader litShader;
        private static Shader clearShader;

        internal static Mesh Obj(string path)
        {
            List<Vector3> v = new List<Vector3>();
            List<Vector2> vt = new List<Vector2>();
            List<Vector3> vn = new List<Vector3>();
            List<Vector3> pos = new List<Vector3>();
            List<Vector2> uv = new List<Vector2>();
            List<Vector3> nor = new List<Vector3>();
            List<int> tris = new List<int>();
            Dictionary<string, int> seen = new Dictionary<string, int>();
            foreach (string raw in File.ReadAllLines(path))
            {
                string line = raw.Trim();
                if (line.Length == 0 || line[0] == '#')
                {
                    continue;
                }
                string[] s = line.Split(new[] { ' ', '\t' }, StringSplitOptions.RemoveEmptyEntries);
                switch (s[0])
                {
                    case "v":
                        v.Add(new Vector3(-F(s[1]), F(s[2]), F(s[3])));
                        break;
                    case "vt":
                        vt.Add(new Vector2(F(s[1]), F(s[2])));
                        break;
                    case "vn":
                        vn.Add(new Vector3(-F(s[1]), F(s[2]), F(s[3])));
                        break;
                    case "f":
                        int[] corner = new int[s.Length - 1];
                        for (int i = 1; i < s.Length; i++)
                        {
                            int idx;
                            if (!seen.TryGetValue(s[i], out idx))
                            {
                                string[] parts = s[i].Split('/');
                                idx = pos.Count;
                                pos.Add(v[int.Parse(parts[0], CultureInfo.InvariantCulture) - 1]);
                                uv.Add(parts.Length > 1 && parts[1].Length > 0 ? vt[int.Parse(parts[1], CultureInfo.InvariantCulture) - 1] : Vector2.zero);
                                nor.Add(parts.Length > 2 && parts[2].Length > 0 ? vn[int.Parse(parts[2], CultureInfo.InvariantCulture) - 1] : Vector3.up);
                                seen[s[i]] = idx;
                            }
                            corner[i - 1] = idx;
                        }
                        for (int i = 1; i + 1 < corner.Length; i++)
                        {
                            tris.Add(corner[0]);
                            tris.Add(corner[i + 1]);
                            tris.Add(corner[i]);
                        }
                        break;
                }
            }
            Mesh mesh = new Mesh();
            mesh.name = Path.GetFileNameWithoutExtension(path);
            mesh.vertices = pos.ToArray();
            mesh.uv = uv.ToArray();
            mesh.normals = nor.ToArray();
            mesh.triangles = tris.ToArray();
            mesh.RecalculateBounds();
            return mesh;
        }

        private static float F(string s)
        {
            return float.Parse(s, CultureInfo.InvariantCulture);
        }

        internal static Texture2D Png(string path)
        {
            Texture2D tex = new Texture2D(2, 2, TextureFormat.RGBA32, true);
            byte[] bytes = File.ReadAllBytes(path);
            Type conv = AccessTools.TypeByName("UnityEngine.ImageConversion");
            MethodInfo load = conv == null ? null : AccessTools.Method(conv, "LoadImage", new[] { typeof(Texture2D), typeof(byte[]) });
            if (load != null)
            {
                load.Invoke(null, new object[] { tex, bytes });
            }
            else
            {
                AccessTools.Method(typeof(Texture2D), "LoadImage", new[] { typeof(byte[]) }).Invoke(tex, new object[] { bytes });
            }
            tex.wrapMode = TextureWrapMode.Clamp;
            tex.filterMode = FilterMode.Bilinear;
            tex.name = Path.GetFileNameWithoutExtension(path);
            return tex;
        }

        private static Material template;

        private static Material Template()
        {
            if (template != null)
            {
                return template;
            }
            Type spawner = G.T("PickupItemSpawner");
            if (spawner == null)
            {
                return null;
            }
            foreach (Object o in Object.FindObjectsOfType(spawner))
            {
                GameObject prefab = G.Get(o, "m_itemPrefab") as GameObject;
                Renderer r = prefab == null ? null : prefab.GetComponentInChildren<Renderer>(true);
                if (r != null && r.sharedMaterial != null && r.sharedMaterial.HasProperty("_MainTex"))
                {
                    template = r.sharedMaterial;
                    return template;
                }
            }
            return null;
        }

        internal static Material Lit(Texture2D tex)
        {
            Material from = Template();
            if (from != null)
            {
                Material copy = new Material(from);
                copy.mainTexture = tex;
                if (copy.HasProperty("_Color"))
                {
                    copy.color = Color.white;
                }
                return copy;
            }
            if (litShader == null)
            {
                foreach (string n in new[] { "Standard", "Legacy Shaders/Diffuse", "Mobile/Diffuse", "Diffuse" })
                {
                    litShader = Shader.Find(n);
                    if (litShader != null)
                    {
                        break;
                    }
                }
            }
            if (litShader == null)
            {
                return Clear(tex, Color.white);
            }
            Material m = new Material(litShader);
            m.mainTexture = tex;
            m.color = Color.white;
            if (m.HasProperty("_Glossiness"))
            {
                m.SetFloat("_Glossiness", 0.15f);
            }
            return m;
        }

        internal static Material Clear(Texture2D tex, Color tint)
        {
            if (clearShader == null)
            {
                foreach (string n in new[] { "Sprites/Default", "UI/Default", "Unlit/Transparent", "Particles/Alpha Blended" })
                {
                    clearShader = Shader.Find(n);
                    if (clearShader != null)
                    {
                        break;
                    }
                }
            }
            Material m = new Material(clearShader);
            m.mainTexture = tex;
            m.color = tint;
            m.renderQueue = 3000;
            return m;
        }

        internal static string Shaders()
        {
            return (template != null ? template.shader.name + " from " + template.name : (litShader == null ? "none" : litShader.name)) + " / " + (clearShader == null ? "none" : clearShader.name);
        }

        internal static GameObject Prop(string name, Mesh mesh, Material mat, Transform parent)
        {
            GameObject go = new GameObject(name);
            if (parent != null)
            {
                go.transform.SetParent(parent, false);
            }
            go.AddComponent<MeshFilter>().sharedMesh = mesh;
            MeshRenderer r = go.AddComponent<MeshRenderer>();
            r.sharedMaterial = mat;
            r.shadowCastingMode = UnityEngine.Rendering.ShadowCastingMode.Off;
            r.receiveShadows = false;
            return go;
        }
    }

    internal sealed class Banner
    {
        private readonly Texture2D plate;
        private Font font;
        private GUIStyle style;

        internal Banner(Texture2D plate)
        {
            this.plate = plate;
        }

        internal void Draw(string text, float alpha, Color ink)
        {
            if (alpha <= 0.01f || Event.current.type != EventType.Repaint)
            {
                return;
            }
            if (style == null)
            {
                foreach (Font f in Resources.FindObjectsOfTypeAll<Font>())
                {
                    if (f != null && f.name == "Header_Font")
                    {
                        font = f;
                    }
                }
                style = new GUIStyle();
                style.font = font;
                style.alignment = TextAnchor.MiddleCenter;
                style.fontStyle = font == null ? FontStyle.Bold : FontStyle.Normal;
            }
            float w = Mathf.Min(Screen.width * 0.5f, 900f);
            float h = w / 4f;
            float pop = Mathf.Clamp01(alpha * 1.4f);
            Rect r = new Rect((Screen.width - w * pop) / 2f, Screen.height * 0.13f, w * pop, h * pop);
            Color old = GUI.color;
            GUI.color = new Color(1f, 1f, 1f, alpha);
            if (plate != null)
            {
                GUI.DrawTexture(r, plate, ScaleMode.StretchToFill, true);
            }
            style.fontSize = Mathf.RoundToInt(h * 0.36f * pop);
            style.normal.textColor = new Color(0f, 0f, 0f, 0.55f * alpha);
            GUI.Label(new Rect(r.x + 3, r.y + 4, r.width, r.height), text, style);
            style.normal.textColor = new Color(ink.r, ink.g, ink.b, alpha);
            GUI.Label(r, text, style);
            GUI.color = old;
        }
    }

    internal static class Ease
    {
        internal static float Clamp01(float t)
        {
            return t < 0f ? 0f : (t > 1f ? 1f : t);
        }

        internal static float InOut(float t)
        {
            t = Clamp01(t);
            return t * t * (3f - 2f * t);
        }
    }

    internal static class Describe
    {
        internal static string Survey()
        {
            StringBuilder sb = new StringBuilder();
            List<GameObject> all = Kitchen.Stations();
            Vector3 size = Kitchen.CellSize;
            sb.Append(all.Count).Append(" stations, cell ").Append(size.x.ToString("0.00")).Append('x').Append(size.z.ToString("0.00")).Append(':');
            sb.Append(" cameras");
            foreach (Camera c in Camera.allCameras)
            {
                sb.Append(' ').Append(c.name).Append("(d").Append(c.depth).Append(c.targetTexture != null ? ",rt" : string.Empty).Append(c.orthographic ? ",ortho" : string.Empty).Append(",m").Append(c.cullingMask).Append(')');
            }
            Camera pick = Kitchen.Camera;
            sb.Append(" pick ").Append(pick == null ? "none" : pick.name).Append(';');
            Type spawner = G.T("PickupItemSpawner");
            foreach (GameObject go in all)
            {
                sb.Append(' ').Append(go.name);
                Component sp = spawner == null ? null : go.GetComponent(spawner);
                GameObject item = sp == null ? null : G.Get(sp, "m_itemPrefab") as GameObject;
                if (item != null)
                {
                    sb.Append('[').Append(item.name).Append(']');
                }
                sb.Append('@').Append(Kitchen.Registered(go)).Append(Kitchen.Movable(go) ? string.Empty : "*");
            }
            return sb.ToString();
        }

        internal static string Cells(IEnumerable<GameObject> list)
        {
            StringBuilder sb = new StringBuilder();
            foreach (GameObject go in list)
            {
                if (sb.Length > 0)
                {
                    sb.Append(", ");
                }
                sb.Append(go.name).Append('@').Append(Kitchen.Registered(go));
            }
            return sb.ToString();
        }
    }
}
