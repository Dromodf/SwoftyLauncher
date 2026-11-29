using System;
using System.Collections.Generic;
using System.IO;
using UnityEngine;

namespace Swofty.Overcooked2.Core
{
    internal sealed partial class LevelEditor
    {
        private const float PaletteWidth = 304f;
        private const float RightWidth = 352f;
        private const float TopY = 84f;
        private const int Columns = 4;

        private sealed class Card
        {
            internal LevelFile Mine;
            internal BaseKitchen Kitchen;
            internal EditorIcon Image;
            internal string Title;
            internal string Sub;
        }

        private readonly List<Card> cards = new List<Card>();
        private int pick;
        private Vector2 pickScroll;
        private Vector2 paletteScroll;
        private Vector2 rightScroll;
        private bool addingRecipe;

        private float Scale
        {
            get { return Math.Max(0.5f, Screen.height / 1080f); }
        }

        private float W
        {
            get { return Screen.width / Scale; }
        }

        private float H
        {
            get { return Screen.height / Scale; }
        }

        private int MineCount
        {
            get
            {
                int n = 0;
                foreach (Card c in cards)
                {
                    if (c.Mine != null)
                    {
                        n++;
                    }
                }
                return n;
            }
        }

        private static float Ease(float t)
        {
            return t * t * (3f - 2f * t);
        }

        private void Block(Rect r)
        {
            if (Event.current.type == EventType.Layout || Event.current.type == EventType.Repaint)
            {
                blockers.Add(r);
            }
        }

        private void BuildCards()
        {
            cards.Clear();
            pick = 0;
            string levels = LevelRunner.LevelsDir;
            string dir = levels == null ? null : LevelStore.MineDir(levels);
            if (dir != null && Directory.Exists(dir))
            {
                string[] dirs = Directory.GetDirectories(dir);
                Array.Sort(dirs, StringComparer.Ordinal);
                foreach (string d in dirs)
                {
                    try
                    {
                        Card c = new Card();
                        c.Mine = LevelStore.Load(d);
                        c.Title = c.Mine.Name;
                        c.Sub = c.Mine.Base.Title + " · v" + c.Mine.Version;
                        string thumb = Path.Combine(d, "thumbnail.png");
                        if (File.Exists(thumb))
                        {
                            Texture2D t = Thumbnail.Load(File.ReadAllBytes(thumb));
                            c.Image = new EditorIcon();
                            c.Image.Texture = t;
                        }
                        cards.Add(c);
                    }
                    catch (Exception e)
                    {
                        CoreHost.Instance.Log.Warn("level editor: skipped " + d + ": " + e.Message);
                    }
                }
            }
            foreach (BaseKitchen k in BaseKitchens.All)
            {
                Card c = new Card();
                c.Kitchen = k;
                c.Title = k.Title;
                c.Sub = KitchenFacts.Pretty(k.Theme) + (k.Dlc >= 0 ? " · DLC" : string.Empty);
                c.Image = EditorIcon.Of(k.Screenshot);
                cards.Add(c);
            }
        }

        private void PickerKeys()
        {
            if (cards.Count == 0)
            {
                if (Input.GetKeyDown(KeyCode.Escape))
                {
                    ClosePicker();
                }
                return;
            }
            int mine = MineCount;
            int section = pick < mine ? 0 : 1;
            int start = section == 0 ? 0 : mine;
            int count = section == 0 ? mine : cards.Count - mine;
            int local = pick - start;
            if (Input.GetKeyDown(KeyCode.Escape))
            {
                ClosePicker();
                CoreHost.Instance.Log.Info("level editor: picker closed");
                return;
            }
            if (Input.GetKeyDown(KeyCode.RightArrow) || Input.GetKeyDown(KeyCode.D))
            {
                pick = Math.Min(cards.Count - 1, pick + 1);
            }
            else if (Input.GetKeyDown(KeyCode.LeftArrow) || Input.GetKeyDown(KeyCode.A))
            {
                pick = Math.Max(0, pick - 1);
            }
            else if (Input.GetKeyDown(KeyCode.DownArrow) || Input.GetKeyDown(KeyCode.S))
            {
                if (local + Columns < count)
                {
                    pick += Columns;
                }
                else if (section == 0 && cards.Count > mine)
                {
                    pick = mine + Math.Min(local % Columns, cards.Count - mine - 1);
                }
            }
            else if (Input.GetKeyDown(KeyCode.UpArrow) || Input.GetKeyDown(KeyCode.W))
            {
                if (local - Columns >= 0)
                {
                    pick -= Columns;
                }
                else if (section == 1 && mine > 0)
                {
                    int rows = (mine + Columns - 1) / Columns;
                    pick = Math.Min(mine - 1, (rows - 1) * Columns + local % Columns);
                }
            }
            else if (Input.GetKeyDown(KeyCode.Return) || Input.GetKeyDown(KeyCode.Space) || Input.GetKeyDown(KeyCode.KeypadEnter))
            {
                OpenCard(cards[pick], false);
            }
            else if (Input.GetKeyDown(KeyCode.P) || Input.GetKeyDown(KeyCode.F5))
            {
                OpenCard(cards[pick], true);
            }
        }

        private void OpenCard(Card c, bool play)
        {
            if (c.Mine != null && play)
            {
                ClosePicker();
                CustomLevels.Play(c.Mine);
            }
            else if (c.Mine != null)
            {
                Open(c.Mine);
            }
            else if (!play)
            {
                Open(NewLevel(c.Kitchen));
            }
        }

        private void OnGUI()
        {
            if (view == View.Hidden || capturing || (view == View.Kitchen && !Shown))
            {
                return;
            }
            if (skin == null)
            {
                skin = EditorSkin.Build();
            }
            if (Event.current.type == EventType.Layout)
            {
                blockers.Clear();
            }
            Matrix4x4 old = GUI.matrix;
            GUI.matrix = Matrix4x4.TRS(Vector3.zero, Quaternion.identity, new Vector3(Scale, Scale, 1f));
            try
            {
                if (view == View.Picker)
                {
                    PickerGui();
                }
                else if (model != null)
                {
                    KitchenGui();
                }
            }
            catch (ExitGUIException)
            {
                GUI.matrix = old;
                GUI.color = Color.white;
                throw;
            }
            catch (Exception e)
            {
                CoreHost.Instance.Log.Error("level editor ui: " + Events.Describe(e));
                if (view == View.Picker)
                {
                    ClosePicker();
                }
            }
            GUI.matrix = old;
            GUI.color = Color.white;
        }

        private void PickerGui()
        {
            GUI.DrawTexture(new Rect(0, 0, W, H), skin.Shade);
            float width = Math.Min(W - 80f, 1320f);
            Rect r = new Rect((W - width) / 2f, 60f, width, H - 120f);
            GUI.Box(r, GUIContent.none, skin.Modal);
            Rect inner = new Rect(r.x + 32f, r.y + 26f, r.width - 64f, r.height - 52f);
            GUI.Label(new Rect(inner.x, inner.y, 600f, 44f), "LEVEL EDITOR", skin.Big);
            GUI.Label(new Rect(inner.x, inner.y + 48f, inner.width - 260f, 26f), "Build on one of the game's kitchens, or open one of your levels.", skin.Small);
            if (GUI.Button(new Rect(inner.xMax - 150f, inner.y + 4f, 150f, 44f), "CLOSE  Esc", skin.Soft))
            {
                ClosePicker();
                GUIUtility.ExitGUI();
                return;
            }
            Rect list = new Rect(inner.x, inner.y + 92f, inner.width, inner.height - 136f);
            float cardW = (list.width - 24f - (Columns - 1) * 18f) / Columns;
            float cardH = cardW * 9f / 16f + 62f;
            int mine = MineCount;
            int mineRows = (mine + Columns - 1) / Columns;
            int kitchenRows = (cards.Count - mine + Columns - 1) / Columns;
            float contentH = (mine > 0 ? 40f + mineRows * (cardH + 18f) + 12f : 0f) + 40f + kitchenRows * (cardH + 18f);
            float selY = CardY(pick, mine, cardH);
            if (Event.current.type == EventType.Layout)
            {
                if (selY < pickScroll.y)
                {
                    pickScroll.y = selY;
                }
                else if (selY + cardH > pickScroll.y + list.height)
                {
                    pickScroll.y = selY + cardH - list.height + 8f;
                }
            }
            pickScroll = GUI.BeginScrollView(list, pickScroll, new Rect(0, 0, list.width - 24f, contentH));
            float y = 0f;
            if (mine > 0)
            {
                GUI.Label(new Rect(0, y, 600f, 34f), "YOUR LEVELS", skin.Heading);
                y += 40f;
                for (int i = 0; i < mine; i++)
                {
                    DrawCard(i, new Rect((i % Columns) * (cardW + 18f), y + (i / Columns) * (cardH + 18f), cardW, cardH));
                }
                y += mineRows * (cardH + 18f) + 12f;
            }
            GUI.Label(new Rect(0, y, 800f, 34f), "NEW LEVEL: PICK A BASE KITCHEN", skin.Heading);
            y += 40f;
            for (int i = mine; i < cards.Count; i++)
            {
                int j = i - mine;
                DrawCard(i, new Rect((j % Columns) * (cardW + 18f), y + (j / Columns) * (cardH + 18f), cardW, cardH));
            }
            GUI.EndScrollView();
            Rect legend = new Rect(inner.x, inner.yMax - 34f, inner.width, 34f);
            KeyRow(legend, new[] { "Arrows", "move" }, new[] { "Enter", cards.Count > 0 && cards[pick].Mine != null ? "edit" : "build on this kitchen" }, new[] { "P", "play your level" }, new[] { "Esc", "close" });
            if (cards.Count == 0)
            {
                GUI.Label(new Rect(inner.x, inner.y + 140f, inner.width, 40f), "No kitchens found yet: open the editor from the main menu.", skin.Label);
            }
        }

        private float CardY(int index, int mine, float cardH)
        {
            if (index < mine)
            {
                return 40f + (index / Columns) * (cardH + 18f);
            }
            float y = mine > 0 ? 40f + ((mine + Columns - 1) / Columns) * (cardH + 18f) + 12f : 0f;
            return y + 40f + ((index - mine) / Columns) * (cardH + 18f);
        }

        private void DrawCard(int i, Rect r)
        {
            Card c = cards[i];
            bool on = i == pick;
            if (GUI.Button(r, GUIContent.none, on ? skin.CardOn : skin.Card))
            {
                pick = i;
                OpenCard(c, false);
                GUIUtility.ExitGUI();
                return;
            }
            Rect img = new Rect(r.x + 8f, r.y + 8f, r.width - 16f, (r.width - 16f) * 9f / 16f);
            GUI.DrawTexture(img, skin.Shade);
            if (c.Image != null)
            {
                c.Image.Draw(img);
            }
            else
            {
                GUI.Label(img, c.Title, skin.SmallCenter);
            }
            GUI.Label(new Rect(r.x + 10f, img.yMax + 6f, r.width - 20f, 24f), c.Title, skin.LabelBold);
            GUI.Label(new Rect(r.x + 10f, img.yMax + 30f, r.width - 20f, 22f), c.Sub, skin.Small);
            if (c.Mine != null && on)
            {
                if (GUI.Button(new Rect(r.xMax - 88f, img.yMax - 40f, 80f, 34f), "PLAY", skin.Button))
                {
                    OpenCard(c, true);
                    GUIUtility.ExitGUI();
                }
            }
        }

        private void KeyRow(Rect r, params string[][] pairs)
        {
            float x = r.x;
            foreach (string[] p in pairs)
            {
                Vector2 k = skin.KeyCap.CalcSize(new GUIContent(p[0]));
                GUI.Label(new Rect(x, r.y + (r.height - k.y) / 2f, k.x, k.y), p[0], skin.KeyCap);
                x += k.x + 6f;
                Vector2 t = skin.Small.CalcSize(new GUIContent(p[1]));
                GUI.Label(new Rect(x, r.y + (r.height - t.y) / 2f, t.x, t.y), p[1], skin.Small);
                x += t.x + 22f;
            }
        }

        private void KitchenGui()
        {
            float e = Ease(panelT);
            TopBar();
            Rect pal = new Rect(12f - (PaletteWidth + 30f) * (1f - e), TopY, PaletteWidth, H - TopY - 74f);
            Rect right = new Rect(W - 12f - RightWidth + (RightWidth + 30f) * (1f - e), TopY, RightWidth, H - TopY - 74f);
            if (e > 0.01f)
            {
                PaletteGui(pal);
                RightGui(right);
            }
            if (e < 0.99f)
            {
                Rect handle = new Rect(12f, TopY, 150f, 40f);
                Block(handle);
                if (GUI.Button(handle, "PANELS  H", skin.Soft))
                {
                    panelsOpen = true;
                    GUIUtility.ExitGUI();
                }
            }
            StatusBar();
            WorldLabels();
            ToastGui();
            if (modal != Modal.None || modalT > 0.01f)
            {
                GUI.color = new Color(1f, 1f, 1f, Ease(modalT));
                GUI.DrawTexture(new Rect(0, 0, W, H), skin.Shade);
                Block(new Rect(0, 0, W, H));
                if (modal == Modal.Keys)
                {
                    KeysGui();
                }
                else if (modal == Modal.Confirm)
                {
                    ConfirmGui();
                }
                GUI.color = Color.white;
            }
            if (Event.current.type == EventType.Repaint)
            {
                string focused = GUI.GetNameOfFocusedControl();
                typing = !string.IsNullOrEmpty(focused) && focused.StartsWith("swofty.", StringComparison.Ordinal);
            }
        }

        private void TopBar()
        {
            Rect r = new Rect(12f, 12f, W - 24f, 60f);
            Block(r);
            GUI.Box(r, GUIContent.none, skin.Panel);
            GUI.Label(new Rect(r.x + 18f, r.y + 10f, 260f, 40f), "LEVEL EDITOR", skin.Title);
            string name = model.Level.Name + (model.Dirty ? "  •" : string.Empty);
            GUI.Label(new Rect(r.x + 280f, r.y + 8f, 600f, 26f), name, skin.LabelBold);
            GUI.Label(new Rect(r.x + 280f, r.y + 32f, 600f, 22f), "on " + model.Level.Base.Title + (model.Dirty ? ", unsaved changes" : string.IsNullOrEmpty(model.Level.Id) ? ", not saved yet" : ", saved as version " + model.Level.Version), skin.Small);
            float x = r.xMax - 12f;
            x = BarButton(ref x, r, "EXIT", "Esc", skin.Soft, Exit);
            x = BarButton(ref x, r, "SAVE", "Ctrl+S", skin.Button, () => Save(false));
            x = BarButton(ref x, r, "TEST", "F5", skin.Button, () => Test(false));
            x = BarButton(ref x, r, "KEYS", "F1", skin.Soft, () => modal = Modal.Keys);
        }

        private float BarButton(ref float right, Rect bar, string label, string key, GUIStyle style, Action click)
        {
            Vector2 k = skin.KeyCapLight.CalcSize(new GUIContent(key));
            float w = style.CalcSize(new GUIContent(label)).x + 2f * (k.x + 12f);
            Rect b = new Rect(right - w, bar.y + 9f, w, 42f);
            if (GUI.Button(b, label, style))
            {
                click();
                GUIUtility.ExitGUI();
            }
            GUI.Label(new Rect(b.xMax - k.x - 6f, b.y + (b.height - k.y) / 2f, k.x, k.y), key, skin.KeyCapLight);
            right = b.x - 8f;
            return right;
        }

        private void PaletteGui(Rect r)
        {
            Block(r);
            GUI.Box(r, GUIContent.none, skin.Panel);
            GUILayout.BeginArea(new Rect(r.x + 14f, r.y + 12f, r.width - 28f, r.height - 24f));
            GUILayout.BeginHorizontal();
            GUILayout.Label("PALETTE", skin.Title);
            GUILayout.FlexibleSpace();
            if (GUILayout.Button("<", skin.Soft, GUILayout.Width(40f), GUILayout.Height(34f)))
            {
                panelsOpen = false;
                GUIUtility.ExitGUI();
            }
            GUILayout.EndHorizontal();
            float x = 0f;
            float y = 0f;
            Rect chips = GUILayoutUtility.GetRect(r.width - 28f, 76f);
            for (int i = 0; i < palette.Count; i++)
            {
                Vector2 size = skin.Chip.CalcSize(new GUIContent(palette[i].Name));
                if (x + size.x > chips.width)
                {
                    x = 0f;
                    y += size.y + 6f;
                }
                if (GUI.Button(new Rect(chips.x + x, chips.y + y, size.x, size.y), palette[i].Name, i == cat ? skin.ChipOn : skin.Chip))
                {
                    PickSlot(i, 0);
                    GUIUtility.ExitGUI();
                }
                x += size.x + 6f;
            }
            GUILayout.BeginHorizontal();
            KeyHint("Tab", "category");
            KeyHint("Q E", "object");
            KeyHint("1-9", "slot");
            GUILayout.EndHorizontal();
            GUILayout.Space(6f);
            paletteScroll = GUILayout.BeginScrollView(paletteScroll, false, false, GUIStyle.none, GUI.skin.verticalScrollbar, GUILayout.ExpandHeight(true));
            if (palette.Count > 0)
            {
                List<Slot> slots = palette[cat].Slots;
                const float tile = 86f;
                int perRow = 3;
                for (int i = 0; i < slots.Count; i += perRow)
                {
                    GUILayout.BeginHorizontal();
                    for (int j = i; j < i + perRow && j < slots.Count; j++)
                    {
                        Rect t = GUILayoutUtility.GetRect(tile, tile + 24f, GUILayout.Width(tile), GUILayout.Height(tile + 24f));
                        SlotTile(t, slots[j], j);
                    }
                    GUILayout.EndHorizontal();
                }
            }
            GUILayout.EndScrollView();
            GUILayout.Space(6f);
            GUILayout.BeginHorizontal();
            if (GUILayout.Button("SELECT TOOL", brush == null && carried == null ? skin.Selected : skin.Soft, GUILayout.Height(40f)))
            {
                DropBrush();
                GUIUtility.ExitGUI();
            }
            GUILayout.EndHorizontal();
            string brushText = carried != null ? "Carrying: " + LevelEditModel.Label(carried.Kind, carried.Item, model.Facts) + ", facing " + carried.Rot
                : brush != null ? "Brush: " + LevelEditModel.Label(brush.Kind, brush.Item, model.Facts) + ", facing " + brush.Rot
                : "No brush: click to select, drag to move";
            GUILayout.Label(brushText, skin.Small);
            GUILayout.EndArea();
        }

        private void KeyHint(string key, string what)
        {
            GUILayout.Label(key, skin.KeyCap, GUILayout.ExpandWidth(false));
            GUILayout.Label(what, skin.Small, GUILayout.ExpandWidth(false));
            GUILayout.Space(6f);
        }

        private void SlotTile(Rect t, Slot s, int index)
        {
            bool on = brush != null && carried == null && index == slot;
            if (GUI.Button(t, GUIContent.none, on ? skin.TileOn : skin.Tile))
            {
                PickSlot(cat, index);
                GUIUtility.ExitGUI();
            }
            Rect icon = new Rect(t.x + 12f, t.y + 8f, t.width - 24f, t.width - 24f);
            if (s.Icon != null)
            {
                s.Icon.Draw(icon);
            }
            else
            {
                GUI.Label(icon, s.Label.Substring(0, 1), skin.Big);
            }
            GUI.Label(new Rect(t.x + 2f, t.y + t.width - 12f, t.width - 4f, 36f), s.Label, skin.SmallCenter);
            if (index < 9)
            {
                GUI.Label(new Rect(t.x + 4f, t.y + 4f, 22f, 22f), (index + 1).ToString(), skin.KeyCap);
            }
        }

        private void RightGui(Rect r)
        {
            Block(r);
            GUI.Box(r, GUIContent.none, skin.Panel);
            GUILayout.BeginArea(new Rect(r.x + 14f, r.y + 12f, r.width - 28f, r.height - 24f));
            GUILayout.BeginHorizontal();
            if (GUILayout.Button("INSPECTOR  I", rightTab == "inspector" ? skin.ChipOn : skin.Chip, GUILayout.Height(38f)))
            {
                rightTab = "inspector";
                GUIUtility.ExitGUI();
            }
            if (GUILayout.Button("LEVEL  L", rightTab == "level" ? skin.ChipOn : skin.Chip, GUILayout.Height(38f)))
            {
                rightTab = "level";
                GUIUtility.ExitGUI();
            }
            if (GUILayout.Button(">", skin.Soft, GUILayout.Width(40f), GUILayout.Height(38f)))
            {
                panelsOpen = false;
                GUIUtility.ExitGUI();
            }
            GUILayout.EndHorizontal();
            GUILayout.Space(4f);
            rightScroll = GUILayout.BeginScrollView(rightScroll, false, false, GUIStyle.none, GUI.skin.verticalScrollbar);
            if (rightTab == "level")
            {
                LevelGui();
            }
            else
            {
                InspectorGui();
            }
            GUILayout.EndScrollView();
            GUILayout.EndArea();
        }

        private EditorIcon IconFor(string kind, string item)
        {
            foreach (Category c in palette)
            {
                foreach (Slot s in c.Slots)
                {
                    if (s.Kind == kind && (s.Item == item || item == null))
                    {
                        return s.Icon;
                    }
                }
            }
            return null;
        }

        private void InspectorGui()
        {
            if (carried != null)
            {
                Header(carried.Kind, carried.Item, "CARRYING");
                GUILayout.Label("Facing " + carried.Rot, skin.Label);
                GUILayout.Label("Enter or click puts it down. R turns it. Esc puts it back.", skin.Small);
                return;
            }
            Thing t = Target();
            string where = cursorOnGrid ? "Cell " + cx + ", " + cz : "Off the grid";
            if (t == null)
            {
                GUILayout.Label("EMPTY FLOOR", skin.Heading);
                GUILayout.Label(where, skin.LabelBold);
                bool chef = model.Level.Layout.Chefs.FindIndex(c => c.X == cx && c.Z == cz) >= 0;
                GUILayout.Label(chef ? "A chef starts here. C clears it." : "C makes this a chef start.", skin.Small);
                BrushFit();
                return;
            }
            Header(t.Kind.Name, t.Item, t.Placed ? "PLACED BY YOU" : "FROM THE BASE KITCHEN");
            GUILayout.Space(4f);
            GUILayout.BeginHorizontal();
            GUILayout.Label("Cell " + t.X + ", " + t.Z, skin.LabelBold, GUILayout.Width(120f));
            if (GUILayout.Button("<", skin.Soft, GUILayout.Width(34f), GUILayout.Height(32f)))
            {
                Nudge(t, -rightDx, -rightDz);
                GUIUtility.ExitGUI();
            }
            if (GUILayout.Button("^", skin.Soft, GUILayout.Width(34f), GUILayout.Height(32f)))
            {
                Nudge(t, upDx, upDz);
                GUIUtility.ExitGUI();
            }
            if (GUILayout.Button("v", skin.Soft, GUILayout.Width(34f), GUILayout.Height(32f)))
            {
                Nudge(t, -upDx, -upDz);
                GUIUtility.ExitGUI();
            }
            if (GUILayout.Button(">", skin.Soft, GUILayout.Width(34f), GUILayout.Height(32f)))
            {
                Nudge(t, rightDx, rightDz);
                GUIUtility.ExitGUI();
            }
            GUILayout.EndHorizontal();
            GUILayout.BeginHorizontal();
            GUILayout.Label("Facing " + t.Rot, skin.LabelBold, GUILayout.Width(120f));
            if (GUILayout.Button("TURN LEFT", skin.Soft, GUILayout.Height(32f)))
            {
                model.Rotate(t.X, t.Z, t.Kind.Layer, -90);
                GUIUtility.ExitGUI();
            }
            if (GUILayout.Button("TURN RIGHT", skin.Soft, GUILayout.Height(32f)))
            {
                model.Rotate(t.X, t.Z, t.Kind.Layer, 90);
                GUIUtility.ExitGUI();
            }
            GUILayout.EndHorizontal();
            if (t.Kind.Name == "crate")
            {
                GUILayout.Label("INGREDIENT", skin.Heading);
                GUILayout.BeginHorizontal();
                List<string> items = new List<string>(scan.Ingredients.Keys);
                int at = Math.Max(0, items.IndexOf(t.Item));
                if (GUILayout.Button("<", skin.Soft, GUILayout.Width(40f), GUILayout.Height(40f)))
                {
                    string next = items[(at - 1 + items.Count) % items.Count];
                    model.Edit(t.X, t.Z, t.Kind.Layer, p => p.Item = next);
                    GUIUtility.ExitGUI();
                }
                Rect ic = GUILayoutUtility.GetRect(40f, 40f, GUILayout.Width(40f), GUILayout.Height(40f));
                EditorIcon icon = IconFor("crate", t.Item);
                if (icon != null)
                {
                    icon.Draw(ic);
                }
                GUILayout.Label(model.Facts.Title(t.Item), skin.LabelBold, GUILayout.Height(40f));
                if (GUILayout.Button(">", skin.Soft, GUILayout.Width(40f), GUILayout.Height(40f)))
                {
                    string next = items[(at + 1) % items.Count];
                    model.Edit(t.X, t.Z, t.Kind.Layer, p => p.Item = next);
                    GUIUtility.ExitGUI();
                }
                GUILayout.EndHorizontal();
            }
            if (t.Kind.Layer == KindLayer.Station)
            {
                Thing on = model.At(t.X, t.Z, KindLayer.Item);
                if (on != null)
                {
                    GUILayout.BeginHorizontal();
                    GUILayout.Label("Holding a " + model.Label(on).ToLowerInvariant(), skin.Label);
                    if (GUILayout.Button("SELECT", skin.Soft, GUILayout.Width(90f), GUILayout.Height(32f)))
                    {
                        Select(on.X, on.Z, KindLayer.Item);
                        GUIUtility.ExitGUI();
                    }
                    GUILayout.EndHorizontal();
                }
            }
            else
            {
                Thing under = model.At(t.X, t.Z, KindLayer.Station);
                if (under != null && GUILayout.Button("SELECT THE " + model.Label(under).ToUpperInvariant() + " UNDER IT", skin.Soft, GUILayout.Height(32f)))
                {
                    Select(under.X, under.Z, KindLayer.Station);
                }
            }
            GUILayout.Space(8f);
            GUILayout.BeginHorizontal();
            if (GUILayout.Button("MOVE  M", skin.Soft, GUILayout.Height(40f)))
            {
                cx = t.X;
                cz = t.Z;
                PickUp(t.X, t.Z);
                GUIUtility.ExitGUI();
            }
            if (GUILayout.Button("COPY  Ctrl+C", skin.Soft, GUILayout.Height(40f)))
            {
                cx = t.X;
                cz = t.Z;
                Copy();
                GUIUtility.ExitGUI();
            }
            GUILayout.EndHorizontal();
            if (GUILayout.Button("REMOVE  Del", skin.Button, GUILayout.Height(40f)))
            {
                if (model.Remove(t.X, t.Z) != null)
                {
                    hasSel = false;
                }
                GUIUtility.ExitGUI();
            }
            BrushFit();
        }

        private void Header(string kind, string item, string caption)
        {
            GUILayout.Label(caption, skin.Heading);
            GUILayout.BeginHorizontal();
            Rect ic = GUILayoutUtility.GetRect(72f, 72f, GUILayout.Width(72f), GUILayout.Height(72f));
            EditorIcon icon = IconFor(kind, item);
            GUI.Box(ic, GUIContent.none, skin.Tile);
            if (icon != null)
            {
                icon.Draw(new Rect(ic.x + 6f, ic.y + 6f, ic.width - 12f, ic.height - 12f));
            }
            GUILayout.BeginVertical();
            GUILayout.Label(LevelEditModel.Label(kind, item, model.Facts), skin.Title);
            GUILayout.EndVertical();
            GUILayout.EndHorizontal();
        }

        private void Nudge(Thing t, int dx, int dz)
        {
            int tx = t.X + dx;
            int tz = t.Z + dz;
            LevelPlacement p = t.ToPlacement();
            p.X = tx;
            p.Z = tz;
            Fit fit = model.CanPlace(p);
            if (!fit.Ok)
            {
                Toast("Can't move there: " + fit.Reason, true);
                return;
            }
            if (model.Move(t.X, t.Z, t.Kind.Layer, tx, tz))
            {
                Select(tx, tz, t.Kind.Layer);
                cx = tx;
                cz = tz;
            }
        }

        private void BrushFit()
        {
            Fit fit;
            LevelPlacement p = PreviewPlacement(out fit);
            if (p == null)
            {
                return;
            }
            GUILayout.Space(10f);
            string what = LevelEditModel.Label(p.Kind, p.Item, model.Facts);
            if (fit.Kind == FitKind.Blocked)
            {
                GUILayout.Label(what + " can't go here: " + fit.Reason + ".", skin.Problem);
            }
            else if (fit.Kind == FitKind.Replaces)
            {
                GUILayout.Label(what + " " + fit.Reason + ".", skin.Warning);
            }
            else
            {
                GUILayout.Label(what + " fits here.", skin.Good);
            }
        }

        private void LevelGui()
        {
            LevelFile l = model.Level;
            GUILayout.Label("NAME", skin.Heading);
            GUI.SetNextControlName("swofty.name");
            string name = GUILayout.TextField(l.Name ?? string.Empty, 60, skin.Field);
            if (name != l.Name)
            {
                model.Change("name", () => { model.Level.Name = name; return true; });
            }
            GUILayout.Label("DESCRIPTION", skin.Heading);
            GUI.SetNextControlName("swofty.description");
            string description = GUILayout.TextArea(l.Description ?? string.Empty, 280, skin.Field, GUILayout.Height(84f));
            if (description != l.Description)
            {
                model.Change("description", () => { model.Level.Description = description; return true; });
            }
            GUILayout.Label("BASE KITCHEN", skin.Heading);
            GUILayout.Label(l.Base.Title + "  (" + l.Base.Scene + ")", skin.Label);
            GUILayout.Label("PLAYERS", skin.Heading);
            GUILayout.BeginHorizontal();
            for (int n = 1; n <= 4; n++)
            {
                bool inRange = n >= l.Players.Min && n <= l.Players.Max;
                int pick = n;
                if (GUILayout.Button(n.ToString(), inRange ? skin.Selected : skin.Soft, GUILayout.Width(56f), GUILayout.Height(36f)))
                {
                    model.Change(() => Players(model.Level.Players, pick));
                    GUIUtility.ExitGUI();
                }
            }
            GUILayout.EndHorizontal();
            GUILayout.Label("TIME LIMIT", skin.Heading);
            GUILayout.BeginHorizontal();
            if (GUILayout.Button("-30s", skin.Soft, GUILayout.Width(70f), GUILayout.Height(40f)))
            {
                model.Change("time", () => { model.Level.TimeLimit = Math.Max(LevelFile.MinTimeLimit, model.Level.TimeLimit - 30); return true; });
                GUIUtility.ExitGUI();
            }
            GUILayout.Label((l.TimeLimit / 60) + ":" + (l.TimeLimit % 60).ToString("00"), skin.Title, GUILayout.Width(100f));
            if (GUILayout.Button("+30s", skin.Soft, GUILayout.Width(70f), GUILayout.Height(40f)))
            {
                model.Change("time", () => { model.Level.TimeLimit = Math.Min(LevelFile.MaxTimeLimit, model.Level.TimeLimit + 30); return true; });
                GUIUtility.ExitGUI();
            }
            GUILayout.EndHorizontal();
            RecipesGui();
            ChecksGui();
        }

        private static bool Players(LevelPlayers p, int n)
        {
            if (n < p.Min)
            {
                p.Min = n;
            }
            else if (n > p.Max)
            {
                p.Max = n;
            }
            else if (n == p.Min && n < p.Max)
            {
                p.Min = n + 1;
            }
            else if (n == p.Max && n > p.Min)
            {
                p.Max = n - 1;
            }
            else
            {
                return false;
            }
            return true;
        }

        private Recipe FindRecipe(string order)
        {
            foreach (Recipe r in recipes)
            {
                if (r.Order == order)
                {
                    return r;
                }
            }
            return null;
        }

        private void RecipesGui()
        {
            LevelFile l = model.Level;
            GUILayout.Label("RECIPES", skin.Heading);
            if (l.Layout.Recipes.Count == 0)
            {
                GUILayout.Label("The base level's orders:", skin.Small);
                foreach (string order in model.Facts.BaseRecipes)
                {
                    RecipeRow(order, null);
                }
                if (GUILayout.Button("CHANGE THE ORDERS", skin.Soft, GUILayout.Height(36f)))
                {
                    model.Change(() =>
                    {
                        foreach (string order in model.Facts.BaseRecipes)
                        {
                            LevelRecipe r = new LevelRecipe();
                            r.Order = order;
                            model.Level.Layout.Recipes.Add(r);
                        }
                        return true;
                    });
                    GUIUtility.ExitGUI();
                }
            }
            else
            {
                foreach (LevelRecipe r in new List<LevelRecipe>(l.Layout.Recipes))
                {
                    RecipeRow(r.Order, r);
                }
                if (GUILayout.Button(addingRecipe ? "DONE ADDING" : "+ ADD A RECIPE", addingRecipe ? skin.Selected : skin.Soft, GUILayout.Height(36f)))
                {
                    addingRecipe = !addingRecipe;
                    GUIUtility.ExitGUI();
                }
                if (addingRecipe)
                {
                    foreach (Recipe r in recipes)
                    {
                        if (l.Layout.Recipes.Exists(x => x.Order == r.Order))
                        {
                            continue;
                        }
                        GUILayout.BeginHorizontal();
                        Icons(r.Order);
                        GUILayout.Label(r.Title, skin.Label);
                        string order = r.Order;
                        if (GUILayout.Button("ADD", skin.Button, GUILayout.Width(64f), GUILayout.Height(30f)) && model.Level.Layout.Recipes.Count < LevelPlan.MaxRecipes)
                        {
                            model.Change(() =>
                            {
                                LevelRecipe add = new LevelRecipe();
                                add.Order = order;
                                model.Level.Layout.Recipes.Add(add);
                                return true;
                            });
                            GUIUtility.ExitGUI();
                        }
                        GUILayout.EndHorizontal();
                    }
                }
            }
        }

        private void RecipeRow(string order, LevelRecipe recipe)
        {
            Recipe info = FindRecipe(order);
            List<string> missing = model.Missing(order);
            GUILayout.BeginHorizontal();
            Icons(order);
            GUILayout.Label(info == null ? model.Facts.Title(order) : info.Title, missing.Count > 0 ? skin.Problem : skin.Label);
            if (recipe != null)
            {
                string o = order;
                if (GUILayout.Button("-", skin.Soft, GUILayout.Width(30f), GUILayout.Height(30f)))
                {
                    model.Change(() => Weight(o, -0.5f));
                    GUIUtility.ExitGUI();
                }
                GUILayout.Label("x" + recipe.Weight.ToString("0.#"), skin.Small, GUILayout.Width(34f));
                if (GUILayout.Button("+", skin.Soft, GUILayout.Width(30f), GUILayout.Height(30f)))
                {
                    model.Change(() => Weight(o, 0.5f));
                    GUIUtility.ExitGUI();
                }
                if (GUILayout.Button("X", skin.Soft, GUILayout.Width(30f), GUILayout.Height(30f)))
                {
                    model.Change(() => model.Level.Layout.Recipes.RemoveAll(x => x.Order == o) > 0);
                    GUIUtility.ExitGUI();
                }
            }
            GUILayout.EndHorizontal();
        }

        private bool Weight(string order, float by)
        {
            LevelRecipe r = model.Level.Layout.Recipes.Find(x => x.Order == order);
            if (r == null)
            {
                return false;
            }
            r.Weight = Mathf.Clamp(r.Weight + by, 0.5f, 10f);
            return true;
        }

        private void Icons(string order)
        {
            Recipe r = FindRecipe(order);
            if (r == null)
            {
                return;
            }
            List<string> missing = model.Missing(order);
            int shown = 0;
            foreach (string n in r.Needs)
            {
                if (shown++ >= 4)
                {
                    break;
                }
                Rect ic = GUILayoutUtility.GetRect(26f, 26f, GUILayout.Width(26f), GUILayout.Height(26f));
                EditorIcon icon;
                if (missing.Contains(n))
                {
                    GUI.DrawTexture(ic, skin.Shade);
                }
                if (ingredientIcons.TryGetValue(n, out icon))
                {
                    icon.Draw(ic);
                }
            }
        }

        private void ChecksGui()
        {
            GUILayout.Label("CHECKS", skin.Heading);
            if (problems.Count == 0)
            {
                GUILayout.Label("Ready to play: serving hatch, plates and every ingredient are here.", skin.Good);
                return;
            }
            foreach (LevelProblem p in problems)
            {
                GUILayout.Label((p.Serious ? "! " : "- ") + p.Text, p.Serious ? skin.Problem : skin.Warning);
            }
        }

        private void StatusBar()
        {
            Rect r = new Rect(12f, H - 58f, W - 24f, 46f);
            Block(r);
            GUI.Box(r, GUIContent.none, skin.Bar);
            float x = r.x + 16f;
            x = Segment(x, r, "CELL", cursorOnGrid ? cx + ", " + cz : "-", 130f);
            string tool = carried != null ? "CARRYING " + LevelEditModel.Label(carried.Kind, carried.Item, model.Facts)
                : dragging ? "MOVING"
                : brush != null ? "PLACE " + LevelEditModel.Label(brush.Kind, brush.Item, model.Facts) + " " + brush.Rot
                : "SELECT";
            x = Segment(x, r, "TOOL", tool, 330f);
            string state = model.Dirty ? "UNSAVED" : string.IsNullOrEmpty(model.Level.Id) ? "NEW" : "SAVED v" + model.Level.Version;
            Color old = GUI.contentColor;
            GUI.contentColor = model.Dirty ? new Color(1f, 0.72f, 0.4f) : new Color(0.65f, 0.95f, 0.6f);
            x = Segment(x, r, "LEVEL", state, 170f);
            GUI.contentColor = old;
            int serious = Serious().Count;
            if (problems.Count > 0)
            {
                GUI.contentColor = serious > 0 ? new Color(1f, 0.5f, 0.42f) : new Color(1f, 0.82f, 0.45f);
                Rect chip = new Rect(x, r.y + 7f, 170f, 32f);
                if (GUI.Button(chip, (serious > 0 ? "! " : "") + problems.Count + (problems.Count == 1 ? " CHECK" : " CHECKS"), skin.BarStrong))
                {
                    rightTab = "level";
                    panelsOpen = true;
                    GUIUtility.ExitGUI();
                }
                GUI.contentColor = old;
                x += 180f;
            }
            GUI.Label(new Rect(x, r.y, r.xMax - x - 12f, r.height), Hint(), skin.BarText);
        }

        private float Segment(float x, Rect bar, string label, string value, float width)
        {
            GUI.Label(new Rect(x, bar.y, 60f, bar.height), label, skin.BarText);
            GUI.Label(new Rect(x + 56f, bar.y, width - 60f, bar.height), value, skin.BarStrong);
            return x + width;
        }

        private string Hint()
        {
            List<string> hints = new List<string>();
            if (carried != null)
            {
                hints.Add("Enter put down");
                hints.Add("R turn");
                hints.Add("Esc put back");
            }
            else if (brush != null)
            {
                hints.Add("Enter or click place");
                hints.Add("R turn");
                hints.Add("Q/E next object");
                hints.Add("V select tool");
            }
            else if (cursorOnGrid && model.Top(cx, cz) != null)
            {
                hints.Add("Enter pick up");
                hints.Add("Del remove");
                hints.Add("R turn");
                hints.Add("Ctrl+C copy");
            }
            else
            {
                hints.Add("1-9 pick an object");
                hints.Add("C chef start");
            }
            if (model.Dirty)
            {
                hints.Add("Ctrl+S save");
            }
            hints.Add("F1 all keys");
            return string.Join("   ·   ", hints.ToArray());
        }

        private void WorldLabels()
        {
            Camera cam = Camera.main;
            if (cam == null)
            {
                return;
            }
            float scale = Scale;
            for (int i = 0; i < model.Level.Layout.Chefs.Count; i++)
            {
                LevelCell c = model.Level.Layout.Chefs[i];
                Vector3 p = cam.WorldToScreenPoint(scan.PosOf(c.X, c.Z, scan.FloorY + 0.3f) - pan);
                if (p.z > 0f)
                {
                    GUI.Label(new Rect(p.x / scale - 22f, (Screen.height - p.y) / scale - 14f, 44f, 28f), "P" + (i + 1), skin.Tag);
                }
            }
            if (!cursorOnGrid || modal != Modal.None)
            {
                return;
            }
            Fit fit;
            LevelPlacement pl = PreviewPlacement(out fit);
            if (pl == null || fit.Kind == FitKind.Free)
            {
                return;
            }
            Vector3 s = cam.WorldToScreenPoint(scan.PosOf(cx, cz, scan.FloorY + 1.6f) - pan);
            if (s.z <= 0f)
            {
                return;
            }
            string text = fit.Kind == FitKind.Blocked ? "Can't: " + fit.Reason : "Replaces: " + fit.Reason.Replace("replaces the ", string.Empty);
            Vector2 size = skin.Tag.CalcSize(new GUIContent(text));
            Color old = GUI.backgroundColor;
            GUI.backgroundColor = fit.Kind == FitKind.Blocked ? new Color(1f, 0.45f, 0.4f) : new Color(1f, 0.85f, 0.5f);
            GUI.Label(new Rect(s.x / scale - size.x / 2f, (Screen.height - s.y) / scale - size.y, size.x, size.y), text, skin.Tag);
            GUI.backgroundColor = old;
        }

        private void ToastGui()
        {
            float age = Time.realtimeSinceStartup - toastAt;
            if (toast == null || age > 4f)
            {
                return;
            }
            float alpha = Mathf.Clamp01(Math.Min(age * 6f, (4f - age) * 2f));
            Color old = GUI.color;
            GUI.color = new Color(1f, 1f, 1f, alpha * old.a);
            GUIStyle style = toastBad ? skin.ToastBad : skin.Toast;
            float width = Math.Min(760f, style.CalcSize(new GUIContent(toast)).x + 40f);
            float height = style.CalcHeight(new GUIContent(toast), width);
            GUI.Label(new Rect((W - width) / 2f, TopY + 8f - (1f - Math.Min(1f, age * 6f)) * 12f, width, height), toast, style);
            GUI.color = old;
        }

        private void KeysGui()
        {
            float width = Math.Min(W - 80f, 1240f);
            float height = Math.Min(H - 80f, 860f);
            Rect r = new Rect((W - width) / 2f, (H - height) / 2f + (1f - Ease(modalT)) * 30f, width, height);
            GUI.Box(r, GUIContent.none, skin.Modal);
            GUI.Label(new Rect(r.x + 32f, r.y + 22f, 500f, 48f), "KEYS", skin.Big);
            GUI.Label(new Rect(r.x + 32f, r.y + 70f, r.width - 64f, 24f), "Every action works with the keyboard alone. F1, ? or Esc closes this.", skin.Small);
            if (GUI.Button(new Rect(r.xMax - 172f, r.y + 24f, 140f, 44f), "CLOSE  F1", skin.Soft))
            {
                modal = Modal.None;
                GUIUtility.ExitGUI();
            }
            List<string> groups = EditorKeymap.Groups();
            float colW = (r.width - 64f - 32f) / 2f;
            float[] colY = { r.y + 108f, r.y + 108f };
            int col = 0;
            foreach (string g in groups)
            {
                int rows = 0;
                foreach (EditorKey k in EditorKeymap.All)
                {
                    if (k.Group == g)
                    {
                        rows++;
                    }
                }
                float blockH = 34f + rows * 31f + 10f;
                col = colY[0] + blockH <= r.yMax - 20f && colY[0] <= colY[1] ? 0 : 1;
                float x = r.x + 32f + col * (colW + 32f);
                float y = colY[col];
                GUI.Label(new Rect(x, y, colW, 30f), g.ToUpperInvariant(), skin.Heading);
                y += 34f;
                foreach (EditorKey k in EditorKeymap.All)
                {
                    if (k.Group != g)
                    {
                        continue;
                    }
                    float kx = x;
                    int shown = 0;
                    foreach (string key in k.Keys)
                    {
                        if (shown++ >= 3)
                        {
                            break;
                        }
                        GUIStyle style = EditorKeymap.IsKeyboard(key) ? skin.KeyCap : skin.Chip;
                        Vector2 size = style.CalcSize(new GUIContent(key));
                        GUI.Label(new Rect(kx, y + 2f, size.x, 25f), key, style);
                        kx += size.x + 5f;
                    }
                    float dx = Math.Max(kx + 8f, x + 300f);
                    float dw = colW - (dx - x);
                    float dh = Math.Max(28f, skin.Label.CalcHeight(new GUIContent(k.Does), dw));
                    GUI.Label(new Rect(dx, y + 2f, dw, dh), k.Does, skin.Label);
                    y += dh + 4f;
                }
                colY[col] = y + 10f;
            }
        }

        private void ConfirmGui()
        {
            float width = 720f;
            float lineH = 0f;
            foreach (string l in confirmLines)
            {
                lineH += skin.Problem.CalcHeight(new GUIContent("! " + l), width - 64f) + 6f;
            }
            float height = 150f + lineH + 60f;
            Rect r = new Rect((W - width) / 2f, (H - height) / 2f + (1f - Ease(modalT)) * 30f, width, height);
            GUI.Box(r, GUIContent.none, skin.Modal);
            GUI.Label(new Rect(r.x + 32f, r.y + 24f, width - 64f, 44f), confirmTitle, skin.Title);
            float y = r.y + 80f;
            foreach (string l in confirmLines)
            {
                float h = skin.Problem.CalcHeight(new GUIContent("! " + l), width - 64f);
                GUI.Label(new Rect(r.x + 32f, y, width - 64f, h), "! " + l, skin.Problem);
                y += h + 6f;
            }
            float bx = r.x + 32f;
            for (int i = 0; i < confirmButtons.Count; i++)
            {
                string label = confirmButtons[i].Key;
                string key = i == 0 ? "Enter" : (i + 1).ToString();
                Vector2 k = skin.KeyCapLight.CalcSize(new GUIContent(key));
                float bw = Math.Max(150f, skin.Button.CalcSize(new GUIContent(label)).x + 2f * (k.x + 14f));
                Rect b = new Rect(bx, r.yMax - 76f, bw, 48f);
                if (GUI.Button(b, label, i == 0 ? skin.Button : skin.Soft))
                {
                    RunConfirm(i);
                    GUIUtility.ExitGUI();
                    return;
                }
                GUI.Label(new Rect(b.xMax - k.x - 6f, b.y + (b.height - k.y) / 2f, k.x, k.y), key, skin.KeyCapLight);
                bx += bw + 12f;
            }
            Vector2 esc = skin.KeyCap.CalcSize(new GUIContent("Esc"));
            GUI.Label(new Rect(r.xMax - 32f - esc.x - 70f, r.yMax - 64f, esc.x, esc.y), "Esc", skin.KeyCap);
            GUI.Label(new Rect(r.xMax - 32f - 64f, r.yMax - 64f, 64f, 24f), "back", skin.Small);
        }
    }
}
