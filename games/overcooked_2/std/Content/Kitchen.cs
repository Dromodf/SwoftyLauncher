using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using UnityEngine;

namespace Swofty.Overcooked2.Content
{
    /// <summary>A cell of the kitchen grid: the square one counter takes.</summary>
    public struct Cell : IEquatable<Cell>
    {
        public readonly int X;
        public readonly int Z;

        public Cell(int x, int z)
        {
            X = x;
            Z = z;
        }

        public bool Equals(Cell other)
        {
            return X == other.X && Z == other.Z;
        }

        public override bool Equals(object obj)
        {
            return obj is Cell && Equals((Cell)obj);
        }

        public override int GetHashCode()
        {
            return (X * 397) ^ Z;
        }

        public static bool operator ==(Cell a, Cell b)
        {
            return a.Equals(b);
        }

        public static bool operator !=(Cell a, Cell b)
        {
            return !a.Equals(b);
        }

        public override string ToString()
        {
            return X + "," + Z;
        }
    }

    /// <summary>
    /// The kitchen being played, for gimmicks: its grid, its stations, the round clock and the camera. Everything
    /// reads the scene as it is now; outside a kitchen there is no grid and the lists are empty.
    /// </summary>
    public static class Kitchen
    {
        /// <summary>A kitchen with a grid is loaded.</summary>
        public static bool Active
        {
            get { return Backend != null && Backend.Active; }
        }

        /// <summary>The size of one cell in metres (x and z).</summary>
        public static Vector3 CellSize
        {
            get { return Need().CellSize; }
        }

        public static Cell CellOf(Vector3 position)
        {
            return Need().CellOf(position);
        }

        /// <summary>The middle of a cell at height <paramref name="y"/>.</summary>
        public static Vector3 PosOf(Cell cell, float y)
        {
            return Need().PosOf(cell, y);
        }

        /// <summary>The station the grid has in a cell, or null.</summary>
        public static GameObject Occupant(Cell cell)
        {
            return Need().Occupant(cell);
        }

        /// <summary>Every station on the grid, by cell (rows of z, then x), so every machine gets the same order.</summary>
        public static IList<GameObject> Stations
        {
            get { return new ReadOnlyCollection<GameObject>(Backend == null ? new List<GameObject>() : Backend.Stations()); }
        }

        /// <summary>The cell the grid has a station in.</summary>
        public static Cell CellOfStation(GameObject station)
        {
            return Need().CellOfStation(station);
        }

        /// <summary>
        /// Moves a station, with what is on it, to a cell and re-registers it there, so chefs can use it in its new
        /// place. The cell must be free. Stations the scene static-batched can't move; see <see cref="Movable"/>.
        /// </summary>
        public static void MoveStation(GameObject station, Cell cell)
        {
            Need().MoveStation(station, cell, true);
        }

        /// <summary>
        /// Takes a station off the grid while a gimmick moves it by hand (chefs can't use it meanwhile), and
        /// <see cref="PutOnGrid"/> puts it back in the cell under it.
        /// </summary>
        public static void TakeOffGrid(GameObject station)
        {
            Need().MoveStation(station, default(Cell), false);
        }

        public static void PutOnGrid(GameObject station)
        {
            Need().MoveStation(station, CellOf(station.transform.position), true);
        }

        /// <summary>False for objects baked into the scene's static batches: their meshes don't move with them.</summary>
        public static bool Movable(GameObject go)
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

        /// <summary>Seconds since the round's clock started, 0 before.</summary>
        public static float RoundTime
        {
            get { return Backend == null ? 0f : Backend.RoundTime; }
        }

        /// <summary>The level's time limit in seconds.</summary>
        public static float TimeLimit
        {
            get { return Need().TimeLimit; }
        }

        /// <summary>The camera that draws the kitchen.</summary>
        public static Camera Camera
        {
            get { return Need().Camera; }
        }

        internal static IKitchenRuntime Backend;

        private static IKitchenRuntime Need()
        {
            if (Backend == null || !Backend.Active)
            {
                throw new InvalidOperationException("no kitchen is loaded");
            }
            return Backend;
        }
    }

    internal interface IKitchenRuntime
    {
        bool Active { get; }

        Vector3 CellSize { get; }

        Cell CellOf(Vector3 position);

        Vector3 PosOf(Cell cell, float y);

        GameObject Occupant(Cell cell);

        List<GameObject> Stations();

        Cell CellOfStation(GameObject station);

        void MoveStation(GameObject station, Cell cell, bool onGrid);

        float RoundTime { get; }

        float TimeLimit { get; }

        Camera Camera { get; }
    }
}
