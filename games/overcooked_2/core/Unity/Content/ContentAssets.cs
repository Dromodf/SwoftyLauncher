using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using Swofty.Overcooked2.Content;
using UnityEngine;

namespace Swofty.Overcooked2.Core
{
    internal static class ContentAssets
    {
        private static readonly Dictionary<string, Texture2D> textures = new Dictionary<string, Texture2D>(StringComparer.Ordinal);
        private static readonly Dictionary<string, Sprite> sprites = new Dictionary<string, Sprite>(StringComparer.Ordinal);
        private static readonly Dictionary<string, Mesh> meshes = new Dictionary<string, Mesh>(StringComparer.Ordinal);
        private static MethodInfo loadImage;
        private static bool loadImageLooked;

        internal static string PathOf(ContentItem item, string relative)
        {
            return relative == null || item.AddonDirectory == null ? null : Path.Combine(item.AddonDirectory, relative);
        }

        internal static Texture2D Texture(string path)
        {
            if (path == null)
            {
                return null;
            }
            Texture2D tex;
            if (textures.TryGetValue(path, out tex) && tex != null)
            {
                return tex;
            }
            tex = new Texture2D(2, 2, TextureFormat.RGBA32, true);
            tex.name = "Swofty " + Path.GetFileName(path);
            tex.hideFlags = HideFlags.DontUnloadUnusedAsset;
            LoadImage(tex, File.ReadAllBytes(path));
            tex.wrapMode = TextureWrapMode.Clamp;
            tex.filterMode = FilterMode.Bilinear;
            textures[path] = tex;
            return tex;
        }

        internal static Sprite Sprite(string path)
        {
            if (path == null)
            {
                return null;
            }
            Sprite s;
            if (sprites.TryGetValue(path, out s) && s != null)
            {
                return s;
            }
            Texture2D tex = Texture(path);
            s = UnityEngine.Sprite.Create(tex, new Rect(0f, 0f, tex.width, tex.height), new Vector2(0.5f, 0.5f), 100f);
            s.name = tex.name;
            s.hideFlags = HideFlags.DontUnloadUnusedAsset;
            sprites[path] = s;
            return s;
        }

        internal static Mesh Mesh(string path, float scale)
        {
            string key = path + "@" + scale.ToString("R", System.Globalization.CultureInfo.InvariantCulture);
            Mesh mesh;
            if (meshes.TryGetValue(key, out mesh) && mesh != null)
            {
                return mesh;
            }
            ObjMesh obj = ObjMesh.Parse(File.ReadAllText(path));
            mesh = new Mesh();
            mesh.name = "Swofty " + Path.GetFileNameWithoutExtension(path);
            mesh.hideFlags = HideFlags.DontUnloadUnusedAsset;
            int n = obj.VertexCount;
            Vector3[] v = new Vector3[n];
            Vector3[] normals = new Vector3[n];
            Vector2[] uv = new Vector2[n];
            for (int i = 0; i < n; i++)
            {
                v[i] = new Vector3(-obj.Positions[i * 3] * scale, obj.Positions[i * 3 + 1] * scale, obj.Positions[i * 3 + 2] * scale);
                normals[i] = new Vector3(-obj.Normals[i * 3], obj.Normals[i * 3 + 1], obj.Normals[i * 3 + 2]);
                uv[i] = new Vector2(obj.Uvs[i * 2], obj.Uvs[i * 2 + 1]);
            }
            int[] tris = obj.Triangles.ToArray();
            for (int i = 0; i < tris.Length; i += 3)
            {
                int t = tris[i + 1];
                tris[i + 1] = tris[i + 2];
                tris[i + 2] = t;
            }
            mesh.vertices = v;
            mesh.uv = uv;
            mesh.triangles = tris;
            if (obj.HasNormals)
            {
                mesh.normals = normals;
            }
            else
            {
                mesh.RecalculateNormals();
            }
            mesh.RecalculateBounds();
            meshes[key] = mesh;
            return mesh;
        }

        internal static Color Colour(string hex, Color fallback)
        {
            if (hex == null || hex.Length != 7)
            {
                return fallback;
            }
            int rgb = Convert.ToInt32(hex.Substring(1), 16);
            return new Color(((rgb >> 16) & 255) / 255f, ((rgb >> 8) & 255) / 255f, (rgb & 255) / 255f, 1f);
        }

        internal static Material Material(Material template, Texture2D tex, string tint)
        {
            bool plain = template == null;
            Material m = new Material(template ?? DefaultTemplate ?? new Material(FallbackShader()));
            if (plain && tex == null)
            {
                m.mainTexture = Texture2D.whiteTexture;
            }
            m.name = "Swofty " + (tex != null ? tex.name : "tint");
            m.hideFlags = HideFlags.DontUnloadUnusedAsset;
            if (tex != null)
            {
                m.mainTexture = tex;
                if (m.HasProperty("_Color"))
                {
                    m.color = ContentAssets.Colour(tint, Color.white);
                }
            }
            else if (tint != null && m.HasProperty("_Color"))
            {
                m.color = ContentAssets.Colour(tint, Color.white);
            }
            return m;
        }

        internal static void ReplaceModel(GameObject root, Mesh mesh, Material material)
        {
            Renderer[] renderers = root.GetComponentsInChildren<Renderer>(true);
            Renderer keep = null;
            foreach (Renderer r in renderers)
            {
                if (r is MeshRenderer && keep == null)
                {
                    keep = r;
                }
            }
            foreach (Renderer r in renderers)
            {
                if (r != keep && !(r is ParticleSystemRenderer))
                {
                    r.enabled = false;
                }
            }
            GameObject holder = new GameObject("Swofty model");
            holder.layer = keep != null ? keep.gameObject.layer : root.layer;
            Transform parent = keep != null ? keep.transform.parent ?? root.transform : root.transform;
            holder.transform.SetParent(parent, false);
            if (keep != null)
            {
                holder.transform.localPosition = keep.transform.localPosition;
                holder.transform.localRotation = Quaternion.identity;
                keep.enabled = false;
            }
            holder.AddComponent<MeshFilter>().sharedMesh = mesh;
            MeshRenderer mr = holder.AddComponent<MeshRenderer>();
            mr.sharedMaterial = material;
        }

        internal static Material DefaultTemplate;

        private static Shader FallbackShader()
        {
            foreach (string name in new[] { "Standard", "Legacy Shaders/Diffuse", "Diffuse", "Unlit/Texture", "Sprites/Default" })
            {
                Shader s = Shader.Find(name);
                if (s != null)
                {
                    return s;
                }
            }
            throw new InvalidOperationException("no shader to draw addon models with: open a kitchen first");
        }

        internal static Material FirstMaterial(GameObject root)
        {
            foreach (Renderer r in root.GetComponentsInChildren<Renderer>(true))
            {
                if (r.sharedMaterial != null)
                {
                    return r.sharedMaterial;
                }
            }
            return null;
        }

        internal static void Tint(GameObject root, string hex)
        {
            if (hex == null)
            {
                return;
            }
            Color c = Colour(hex, Color.white);
            foreach (Renderer r in root.GetComponentsInChildren<Renderer>(true))
            {
                Material[] mats = r.sharedMaterials;
                for (int i = 0; i < mats.Length; i++)
                {
                    if (mats[i] == null)
                    {
                        continue;
                    }
                    Material m = new Material(mats[i]);
                    m.hideFlags = HideFlags.DontUnloadUnusedAsset;
                    if (m.HasProperty("_Color"))
                    {
                        m.color = c;
                    }
                    mats[i] = m;
                }
                r.sharedMaterials = mats;
            }
        }

        private static void LoadImage(Texture2D tex, byte[] png)
        {
            if (!loadImageLooked)
            {
                loadImageLooked = true;
                Type conv = R.T("UnityEngine.ImageConversion");
                loadImage = conv == null ? null : conv.GetMethod("LoadImage", BindingFlags.Public | BindingFlags.Static, null, new[] { typeof(Texture2D), typeof(byte[]) }, null);
                if (loadImage == null)
                {
                    loadImage = typeof(Texture2D).GetMethod("LoadImage", BindingFlags.Public | BindingFlags.Instance, null, new[] { typeof(byte[]) }, null);
                }
            }
            if (loadImage == null)
            {
                throw new MissingMethodException("Texture2D", "LoadImage");
            }
            if (loadImage.IsStatic)
            {
                loadImage.Invoke(null, new object[] { tex, png });
            }
            else
            {
                loadImage.Invoke(tex, new object[] { png });
            }
        }
    }
}
