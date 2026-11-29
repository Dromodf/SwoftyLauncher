---
title: Kitchen and props
description: Content.Prop for scenery and markers the editor places, and Kitchen for gimmicks. The grid, moving stations, the round clock and the camera.
---

# Kitchen and props

```csharp [Carousel.cs]
using Swofty.Overcooked2;
using Swofty.Overcooked2.Content;
using UnityEngine;

namespace Carousel
{
    public sealed class Carousel : IAddon
    {
        public void Load(AddonContext ctx)
        {
            Content.Prop("hub")
                .Name("Carousel Hub")
                .Model("models/hub.obj", "textures/hub.png")
                .OnPlaced((go, cell) => go.AddComponent<Turner>().Hub = cell);
        }
    }

    public sealed class Turner : MonoBehaviour
    {
        public Cell Hub;
        private bool moved;

        private void Update()
        {
            if (moved || Kitchen.RoundTime < 15f)
                return;
            moved = true;
            GameObject station = Kitchen.Occupant(new Cell(Hub.X + 1, Hub.Z));
            if (station != null && Kitchen.Movable(station))
                Kitchen.MoveStation(station, new Cell(Hub.X + 1, Hub.Z + 1));
        }
    }
}
```

A level places Carousel Hubs like any object. Each one learns its cell as the level loads; fifteen seconds into the round the station east of the hub moves a cell north, with what is on it, and chefs use it in its new place.

## Props

```csharp
public sealed class PropBuilder
{
    public PropBuilder Name(string name);
    public PropBuilder Icon(string png);
    public PropBuilder Model(string obj, string png = null, float scale = 1f);
    public PropBuilder Tint(string hex);
    public PropBuilder Blocks(bool blocks = true);
    public PropBuilder OnPlaced(Action<GameObject, Cell> placed);
}
```

- `Model`: without one the prop is an invisible marker, which a gimmick finds with `OnPlaced`.
- `Blocks`: chefs can't walk through its cell. True by default.
- `OnPlaced`: runs for each one the level places, on every machine, while the level loads (before the round starts). An exception is logged and the level carries on.

## Kitchen

```csharp
public static class Kitchen
{
    public static bool Active { get; }
    public static Vector3 CellSize { get; }
    public static Cell CellOf(Vector3 position);
    public static Vector3 PosOf(Cell cell, float y);
    public static GameObject Occupant(Cell cell);
    public static IList<GameObject> Stations { get; }
    public static Cell CellOfStation(GameObject station);
    public static void MoveStation(GameObject station, Cell cell);
    public static void TakeOffGrid(GameObject station);
    public static void PutOnGrid(GameObject station);
    public static bool Movable(GameObject go);
    public static float RoundTime { get; }
    public static float TimeLimit { get; }
    public static Camera Camera { get; }
}

public struct Cell
{
    public readonly int X;
    public readonly int Z;
    public Cell(int x, int z);
}
```

- `Active`: a kitchen with a grid is loaded. Outside one, `Stations` is empty, `RoundTime` is 0 and the rest throw `InvalidOperationException`.
- `Stations`: every counter, board, hob and crate on the grid, by cell, so every machine has the same order.
- `MoveStation`: moves a station and what is on it to a free cell and registers it there. Chefs pick what they face by the grid, so a station moved any other way can't be used.
- `TakeOffGrid`, `PutOnGrid`: for a station a gimmick moves smoothly, by hand: off the grid while it moves, back in the cell under it after.
- `Movable`: false for objects the scene baked into its static batches, whose meshes stay where they were. Stations a level places are movable.
- `RoundTime`: seconds since the round's clock started; `TimeLimit`: the level's limit.
- `Camera`: the camera that draws the kitchen, for screen-space effects.

Run a gimmick from the round clock and the level's own data, never from `Random` or the frame count, so every machine does the same thing at the same time online.

[Assets](./content#assets) loads OBJ and PNG files for props a gimmick builds itself.
