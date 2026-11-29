using System.Collections.Generic;
using Swofty.Maps;
using Swofty.Overcooked2.Content;
using UnityEngine;
using UnityEngine.Rendering;

namespace DungeonWorks
{
    internal sealed class Dressing
    {
        internal const int MaxTorchLights = 4;

        private readonly Works works;
        private readonly Transform root;
        private readonly List<Torch> torches = new List<Torch>();
        private readonly List<Swinger> swingers = new List<Swinger>();
        private readonly List<Drip> drips = new List<Drip>();
        private readonly List<KeyValuePair<Light, float>> dimmed = new List<KeyValuePair<Light, float>>();
        private readonly Color ambientSky;
        private readonly Color ambientEquator;
        private readonly Color ambientGround;
        private readonly Color ambientLight;

        private sealed class Torch
        {
            internal Transform Flame;
            internal Transform Halo;
            internal Material HaloMat;
            internal Light Light;
            internal float Seed;
            internal float Base;
        }

        private sealed class Swinger
        {
            internal Transform Pivot;
            internal float Degrees;
            internal float Period;
            internal float Phase;
            internal float Twist;
        }

        private sealed class Drip
        {
            internal Transform Drop;
            internal Transform Ring;
            internal Material RingMat;
            internal Vector3 Floor;
            internal float Height;
            internal float Period;
            internal float Offset;
        }

        internal Dressing(Works works)
        {
            this.works = works;
            root = new GameObject("Dungeon dressing").transform;
            root.SetParent(works.transform, false);
            ambientSky = RenderSettings.ambientSkyColor;
            ambientEquator = RenderSettings.ambientEquatorColor;
            ambientGround = RenderSettings.ambientGroundColor;
            ambientLight = RenderSettings.ambientLight;
            Mood();
            Bounds b = Stage.StationBounds(Stage.Stations());
            Vector3 centre = new Vector3(b.center.x, b.min.y, b.center.z);
            float floor = b.min.y;
            float back = Wall(centre + Vector3.up * 2.6f, Vector3.forward, b.max.z + 0.3f);
            float left = Wall(centre + Vector3.up * 2.6f + Vector3.forward * 1.5f, Vector3.left, b.min.x - 0.3f);
            float right = Wall(centre + Vector3.up * 2.6f + Vector3.forward * 1.5f, Vector3.right, b.max.x + 0.3f);
            AddTorch(new Vector3(centre.x - 2.2f, floor + 2.75f, back - 0.04f), Vector3.back, 0);
            AddTorch(new Vector3(centre.x + 2.2f, floor + 2.75f, back - 0.04f), Vector3.back, 1);
            AddTorch(new Vector3(left + 0.04f, floor + 2.5f, centre.z + 1.4f), Vector3.right, 2);
            AddTorch(new Vector3(right - 0.04f, floor + 2.5f, centre.z + 1.4f), Vector3.left, 3);
            Bars(back);
            Chain(new Vector3(left + 1.2f, floor + 7.5f, back - 0.5f), 3.2f, 0f);
            Chain(new Vector3(right - 1.0f, floor + 7.5f, back - 0.7f), 2.6f, 1.3f);
            Cage(new Vector3(left + 1.9f, floor + 7.5f, back - 1.1f), 3.4f);
            Web(new Vector3(left + 0.05f, floor + 4.2f, back - 0.05f), 45f);
            Web(new Vector3(right - 0.05f, floor + 4.2f, back - 0.05f), -45f);
            Drips(floor);
            works.Ctx.Log.Info("dungeon dressing: back wall z " + back.ToString("0.0") + ", sides " + left.ToString("0.0") + " / " + right.ToString("0.0") + ", " + torches.Count + " torches, " + drips.Count + " drips, dimmed " + dimmed.Count + " lights");
        }

        private static float Wall(Vector3 from, Vector3 dir, float fallback)
        {
            float best = float.MaxValue;
            Vector3 at = Vector3.zero;
            foreach (RaycastHit hit in Physics.RaycastAll(from, dir, 14f, ~0, QueryTriggerInteraction.Ignore))
            {
                if (hit.distance > 0.5f && hit.distance < best && LayerMask.LayerToName(hit.collider.gameObject.layer) == "Walls")
                {
                    best = hit.distance;
                    at = hit.point;
                }
            }
            if (best == float.MaxValue)
            {
                return fallback;
            }
            return dir.x != 0f ? at.x : at.z;
        }

        private void Mood()
        {
            RenderSettings.ambientSkyColor = Tint(ambientSky, 0.5f);
            RenderSettings.ambientEquatorColor = Tint(ambientEquator, 0.5f);
            RenderSettings.ambientGroundColor = Tint(ambientGround, 0.45f);
            RenderSettings.ambientLight = Tint(ambientLight, 0.5f);
            foreach (Light l in Object.FindObjectsOfType<Light>())
            {
                if (!l.enabled)
                {
                    continue;
                }
                float keep = l.type == LightType.Directional ? 0.55f : (l.color.b > l.color.r ? 0.35f : 0.9f);
                dimmed.Add(new KeyValuePair<Light, float>(l, l.intensity));
                l.intensity *= keep;
            }
        }

        private static Color Tint(Color c, float k)
        {
            return new Color(c.r * k * 0.95f, c.g * k * 1.02f, c.b * k * 1.1f, c.a);
        }

        internal void Restore()
        {
            RenderSettings.ambientSkyColor = ambientSky;
            RenderSettings.ambientEquatorColor = ambientEquator;
            RenderSettings.ambientGroundColor = ambientGround;
            RenderSettings.ambientLight = ambientLight;
            foreach (KeyValuePair<Light, float> p in dimmed)
            {
                if (p.Key != null)
                {
                    p.Key.intensity = p.Value;
                }
            }
        }

        private void AddTorch(Vector3 at, Vector3 facing, int i)
        {
            Transform holder = works.Part("Torch", "torch", works.Opaque, root).transform;
            holder.position = at;
            holder.rotation = Quaternion.LookRotation(facing);
            holder.localScale = Vector3.one * 1.6f;
            Transform flame = Glow.Prop("Flame", works.Mesh("flame"), works.Fx, root).transform;
            flame.position = holder.TransformPoint(new Vector3(0f, 0.47f, 0.37f));
            Material haloMat = new Material(works.Fx);
            Transform halo = Glow.Prop("Halo", works.Mesh("glow"), haloMat, root).transform;
            halo.position = flame.position + Vector3.up * 0.25f;
            GameObject lightGo = new GameObject("Torch light");
            lightGo.transform.SetParent(root, false);
            lightGo.transform.position = flame.position + facing * 0.35f + Vector3.up * 0.3f;
            Light light = lightGo.AddComponent<Light>();
            light.type = LightType.Point;
            light.color = new Color(1f, 0.62f, 0.28f);
            light.range = 6.5f;
            light.intensity = 2.2f;
            light.shadows = LightShadows.None;
            light.renderMode = i < MaxTorchLights ? LightRenderMode.Auto : LightRenderMode.ForceVertex;
            torches.Add(new Torch { Flame = flame, Halo = halo, HaloMat = haloMat, Light = light, Seed = i * 7.31f, Base = light.intensity });
        }

        private void Bars(float back)
        {
            int n = 0;
            foreach (Transform t in Object.FindObjectsOfType<Transform>())
            {
                if (t.name.StartsWith("wizard_window_02", System.StringComparison.Ordinal) && Mathf.Abs(t.position.z - back) < 1.5f)
                {
                    Transform bars = works.Part("Window bars", "bars", works.Opaque, root).transform;
                    bars.position = new Vector3(t.position.x, t.position.y - 2.05f, back - 0.12f);
                    n++;
                }
            }
        }

        private void Chain(Vector3 top, float length, float phase)
        {
            Transform pivot = new GameObject("Hanging chain").transform;
            pivot.SetParent(root, false);
            pivot.position = top;
            int links = Mathf.RoundToInt(length / 0.1f);
            for (int i = 0; i < links; i++)
            {
                Transform l = works.Part("Link", "chain-link", works.Opaque, pivot).transform;
                l.localPosition = new Vector3(0f, -0.1f * i, 0f);
                l.localRotation = Quaternion.Euler(0f, i % 2 == 0 ? 0f : 90f, 0f);
                l.localScale = Vector3.one * 1.5f;
            }
            swingers.Add(new Swinger { Pivot = pivot, Degrees = 2.5f, Period = 4.1f, Phase = phase, Twist = 6f });
        }

        private void Cage(Vector3 top, float length)
        {
            Transform pivot = new GameObject("Hanging cage").transform;
            pivot.SetParent(root, false);
            pivot.position = top;
            int links = Mathf.RoundToInt(length / 0.1f);
            for (int i = 0; i < links; i++)
            {
                Transform l = works.Part("Link", "chain-link", works.Opaque, pivot).transform;
                l.localPosition = new Vector3(0f, -0.1f * i, 0f);
                l.localRotation = Quaternion.Euler(0f, i % 2 == 0 ? 0f : 90f, 0f);
                l.localScale = Vector3.one * 1.5f;
            }
            Transform cage = works.Part("Cage", "cage", works.Opaque, pivot).transform;
            cage.localPosition = new Vector3(0f, -length - 0.95f * 1.1f, 0f);
            cage.localScale = Vector3.one * 1.1f;
            swingers.Add(new Swinger { Pivot = pivot, Degrees = 5.5f, Period = 3.6f, Phase = 0.4f, Twist = 14f });
        }

        private void Web(Vector3 at, float yaw)
        {
            Transform w = Glow.Prop("Cobweb", works.Mesh("web"), works.Fx, root).transform;
            w.position = at;
            w.rotation = Quaternion.Euler(0f, yaw, 0f);
            w.localScale = Vector3.one * 1.3f;
        }

        private void Drips(float floor)
        {
            List<Cell> spots = new List<Cell>();
            Rng rng = new Rng(G.Hash(works.LevelId + "/drips"));
            List<GameObject> stations = Stage.Stations();
            Bounds b = Stage.StationBounds(stations);
            Cell lo = Kitchen.CellOf(b.min);
            Cell hi = Kitchen.CellOf(b.max);
            for (int tries = 0; tries < 60 && spots.Count < 3; tries++)
            {
                Cell c = new Cell(lo.X + rng.Next(hi.X - lo.X + 1), lo.Z + rng.Next(hi.Z - lo.Z + 1));
                bool near = false;
                foreach (Cell s in spots)
                {
                    near |= Mathf.Abs(s.X - c.X) + Mathf.Abs(s.Z - c.Z) < 4;
                }
                if (!near && Kitchen.Walkable(c))
                {
                    spots.Add(c);
                }
            }
            for (int i = 0; i < spots.Count; i++)
            {
                Vector3 p = Kitchen.PosOf(spots[i], floor) + new Vector3((rng.Value() - 0.5f) * 0.5f, 0f, (rng.Value() - 0.5f) * 0.5f);
                Transform puddle = works.Part("Puddle", "puddle", works.Opaque, root).transform;
                puddle.position = p + Vector3.up * 0.012f;
                puddle.rotation = Quaternion.Euler(0f, rng.Value() * 360f, 0f);
                Transform drop = works.Part("Drop", "drop", works.Opaque, root).transform;
                drop.gameObject.SetActive(false);
                Material ringMat = new Material(works.Fx);
                Transform ring = Glow.Prop("Ripple", works.Mesh("ripple"), ringMat, root).transform;
                ring.position = p + Vector3.up * 0.02f;
                ring.gameObject.SetActive(false);
                drips.Add(new Drip { Drop = drop, Ring = ring, RingMat = ringMat, Floor = p, Height = 6.5f, Period = 2.4f + i * 0.45f, Offset = rng.Value() * 2f });
            }
        }

        internal void Update(float round)
        {
            float t = Time.time;
            Camera cam = Kitchen.Camera;
            foreach (Torch tc in torches)
            {
                float n = Mathf.PerlinNoise(t * 3.1f + tc.Seed, tc.Seed * 0.37f);
                float m = Mathf.PerlinNoise(t * 9.7f + tc.Seed * 2f, 1.3f);
                float flicker = 0.78f + 0.3f * n + 0.12f * m;
                tc.Light.intensity = tc.Base * flicker;
                if (cam != null)
                {
                    Vector3 to = cam.transform.position - tc.Flame.position;
                    to.y = 0f;
                    if (to.sqrMagnitude > 0.01f)
                    {
                        tc.Flame.rotation = Quaternion.LookRotation(-to) * Quaternion.Euler(0f, 0f, (n - 0.5f) * 10f);
                    }
                    tc.Halo.rotation = Quaternion.LookRotation(tc.Halo.position - cam.transform.position);
                }
                tc.Flame.localScale = new Vector3(1f + (m - 0.5f) * 0.15f, 0.85f + 0.35f * n, 1f);
                tc.Halo.localScale = Vector3.one * (1.5f + 0.25f * n);
                tc.HaloMat.color = new Color(1f, 1f, 1f, 0.55f + 0.3f * m);
            }
            foreach (Swinger s in swingers)
            {
                float a = Mathf.Sin((t / s.Period + s.Phase) * Mathf.PI * 2f);
                float b = Mathf.Sin((t / (s.Period * 1.7f) + s.Phase) * Mathf.PI * 2f);
                s.Pivot.localRotation = Quaternion.Euler(a * s.Degrees, b * s.Twist, b * s.Degrees * 0.5f);
            }
            foreach (Drip d in drips)
            {
                float q = (t + d.Offset) % d.Period;
                const float Fall = 1.05f;
                if (q < Fall)
                {
                    float p = q / Fall;
                    d.Drop.gameObject.SetActive(true);
                    d.Drop.position = d.Floor + Vector3.up * (d.Height * (1f - p * p));
                    d.Ring.gameObject.SetActive(false);
                }
                else
                {
                    d.Drop.gameObject.SetActive(false);
                    float p = (q - Fall) / 0.9f;
                    bool show = p < 1f;
                    if (d.Ring.gameObject.activeSelf != show)
                    {
                        d.Ring.gameObject.SetActive(show);
                    }
                    if (show)
                    {
                        d.Ring.localScale = Vector3.one * (0.15f + 0.85f * Ease.InOut(p));
                        d.RingMat.color = new Color(1f, 1f, 1f, 0.9f * (1f - p));
                    }
                }
            }
        }
    }
}
