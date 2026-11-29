using System;
using System.Collections.Generic;
using System.Reflection;
using HarmonyLib;
using Swofty.Overcooked2.Content;
using UnityEngine;

namespace Swofty.Overcooked2.Core
{
    internal sealed class ContentKitchenApi : IKitchenRuntime
    {
        private Component flow;
        private float timeLimit = -1f;
        private string scene;

        internal void Reset()
        {
            flow = null;
            timeLimit = -1f;
            scene = null;
        }

        public bool Active
        {
            get { return Grid != null; }
        }

        private static Component Grid
        {
            get
            {
                Type gm = R.T("GridManager");
                if (gm == null || (int)R.SCall(gm, "GetActiveCount") == 0)
                {
                    return null;
                }
                return R.SCall(gm, "GetActive", 0) as Component;
            }
        }

        private static object Index(Cell c)
        {
            return Activator.CreateInstance(R.Need("GridIndex"), new object[] { c.X, 0, c.Z });
        }

        private static Cell CellOfIndex(object index)
        {
            return new Cell((int)R.Get(index, "X"), (int)R.Get(index, "Z"));
        }

        public Vector3 CellSize
        {
            get
            {
                Vector3 a = PosOf(new Cell(0, 0), 0f);
                Vector3 b = PosOf(new Cell(1, 1), 0f);
                return new Vector3(Mathf.Abs(b.x - a.x), 0f, Mathf.Abs(b.z - a.z));
            }
        }

        public Cell CellOf(Vector3 position)
        {
            return CellOfIndex(R.Call(Grid, "GetUnclampedGridLocationFromPos", position));
        }

        public Vector3 PosOf(Cell cell, float y)
        {
            Vector3 p = (Vector3)R.Call(Grid, "GetPosFromGridLocation", Index(cell));
            return new Vector3(p.x, y, p.z);
        }

        public GameObject Occupant(Cell cell)
        {
            return R.Call(Grid, "GetGridOccupant", Index(cell)) as GameObject;
        }

        public List<GameObject> Stations()
        {
            List<GameObject> list = new List<GameObject>();
            Type sgl = R.T("StaticGridLocation");
            Component grid = Grid;
            if (sgl == null || grid == null)
            {
                return list;
            }
            foreach (UnityEngine.Object o in UnityEngine.Object.FindObjectsOfType(sgl))
            {
                Component c = (Component)o;
                if (c.gameObject.activeInHierarchy && R.Get(c, "m_gridManager") as Component == grid)
                {
                    list.Add(c.gameObject);
                }
            }
            list.Sort((a, b) =>
            {
                Cell ca = CellOfStation(a);
                Cell cb = CellOfStation(b);
                int d = ca.Z != cb.Z ? ca.Z.CompareTo(cb.Z) : ca.X.CompareTo(cb.X);
                return d != 0 ? d : string.CompareOrdinal(a.name, b.name);
            });
            return list;
        }

        public Cell CellOfStation(GameObject station)
        {
            Component sgl = station == null ? null : station.GetComponent(R.Need("StaticGridLocation"));
            if (sgl == null)
            {
                throw new ArgumentException((station == null ? "null" : station.name) + " is not a grid station");
            }
            object index = R.Get(sgl, "m_gridIndex");
            return R.Get(sgl, "m_gridManager") == null ? CellOf(station.transform.position) : CellOfIndex(index);
        }

        public void MoveStation(GameObject station, Cell cell, bool onGrid)
        {
            Component sgl = station == null ? null : station.GetComponent(R.Need("StaticGridLocation"));
            if (sgl == null)
            {
                throw new ArgumentException((station == null ? "null" : station.name) + " is not a grid station");
            }
            Component grid = R.Get(sgl, "m_gridManager") as Component ?? Grid;
            object old = R.Get(sgl, "m_gridIndex");
            if (grid != null && R.Get(sgl, "m_gridManager") != null && R.Call(grid, "GetGridOccupant", old) as GameObject == station)
            {
                R.Call(grid, "DeoccupyGrid", old);
            }
            if (!onGrid)
            {
                return;
            }
            GameObject there = Occupant(cell);
            if (there != null && there != station)
            {
                throw new InvalidOperationException("cell " + cell + " has " + there.name);
            }
            Vector3 to = PosOf(cell, station.transform.position.y);
            station.transform.position = to;
            object index = Index(cell);
            R.Set(sgl, "m_gridManager", grid);
            R.Set(sgl, "m_gridIndex", index);
            R.Call(grid, "OccupyGrid", station, index);
        }

        public float RoundTime
        {
            get
            {
                Component f = Flow;
                object timer = f == null ? null : R.Get(f, "RoundTimer");
                return timer == null ? 0f : (float)R.Get(timer, "TimeElapsed");
            }
        }

        private Component Flow
        {
            get
            {
                string now = UnityEngine.SceneManagement.SceneManager.GetActiveScene().name;
                if (scene != now)
                {
                    Reset();
                    scene = now;
                }
                if (flow == null)
                {
                    Type t = R.T("ClientKitchenFlowControllerBase");
                    flow = t == null ? null : UnityEngine.Object.FindObjectOfType(t) as Component;
                }
                return flow;
            }
        }

        public float TimeLimit
        {
            get
            {
                Component f = Flow;
                if (timeLimit < 0f)
                {
                    object config = R.SCall(R.Need("GameUtils"), "GetLevelConfig");
                    MethodInfo m = config == null ? null : AccessTools.Method(config.GetType(), "GetTimeLimit");
                    timeLimit = m == null ? 0f : (float)m.Invoke(config, null);
                }
                return timeLimit;
            }
        }

        public Camera Camera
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
    }
}
