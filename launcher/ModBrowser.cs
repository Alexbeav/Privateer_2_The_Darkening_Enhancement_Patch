using System;
using System.Collections.Generic;
using System.Linq;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace P2Launcher
{
    public partial class MainWindow
    {
        Grid modPanes;
        string selectedPack = "";
        int previewIndex;
        double modOffset;

        void FitModBrowser()
        {
            if (modPanes == null || page != "Mods" || !modPanes.IsArrangeValid || Scroll.ActualHeight < 1) return;
            double top = modPanes.TranslatePoint(new Point(), Page).Y;
            double height = Math.Max(238, Math.Floor(Scroll.ActualHeight - top - Page.Margin.Top - Page.Margin.Bottom));
            if (double.IsNaN(modPanes.Height) || Math.Abs(modPanes.Height - height) >= 1)
                modPanes.Height = height;
        }

        static string ModTitle(Mod mod) => mod.Name == "" ? mod.FileName : mod.Name;

        void BuildModBrowser()
        {
            Grid panes = modPanes = new Grid { Height = 410 };
            AutomationProperties.SetAutomationId(panes, "ModBrowser");
            panes.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(56, GridUnitType.Star) });
            panes.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(44, GridUnitType.Star) });
            var list = new StackPanel();
            var scroll = new ScrollViewer
            {
                Content = list, VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
                HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled, Margin = new Thickness(0, 0, 12, 0)
            };
            AutomationProperties.SetName(scroll, "Mod load order");
            panes.Children.Add(scroll);
            var info = new Grid();
            info.RowDefinitions.Add(new RowDefinition { Height = new GridLength(2, GridUnitType.Star) });
            info.RowDefinitions.Add(new RowDefinition { Height = new GridLength(3, GridUnitType.Star) });
            AutomationProperties.SetAutomationId(info, "ModDetails");
            var right = new Border { Child = info, BorderBrush = Colour("Line"), BorderThickness = new Thickness(1),
                CornerRadius = new CornerRadius(7), Background = Colour("Panel") };
            Grid.SetColumn(right, 1);
            panes.Children.Add(right);
            Page.Children.Add(panes);
            var rows = new Dictionary<Mod, Border>();
            var current = mods.Mods.FirstOrDefault(m => m.FileName == (returnToPack ?? selectedPack)) ?? mods.Mods[0];

            void select(Mod m)
            {
                if (selectedPack != m.FileName) previewIndex = 0;
                rows[m].BringIntoView();
                selectedPack = m.FileName;
                foreach (var row in rows)
                {
                    bool selected = row.Key == m;
                    row.Value.BorderBrush = Colour(selected ? "Accent" : "Line");
                    row.Value.Background = Colour(selected ? "Button" : "Panel");
                    AutomationProperties.SetItemStatus(row.Value, selected ? "Selected" : "");
                }
                info.Children.Clear();
                FillDetails(info, m);
            }
            foreach (Mod mod in mods.Mods)
            {
                var row = PackRow(mod, select);
                list.Children.Add(row);
                rows.Add(mod, row);
            }
            select(current);
            scroll.ScrollToVerticalOffset(modOffset);
            scroll.ScrollChanged += (s, e) => { if (panes == modPanes) modOffset = scroll.VerticalOffset; };
            panes.SizeChanged += (s, e) => FitModBrowser();
            Dispatcher.BeginInvoke(DispatcherPriority.Loaded, (Action)(() =>
            {
                if (modPanes != panes) return;
                FitModBrowser();
                rows[current].BringIntoView();
            }));
        }

        Border PackRow(Mod mod, Action<Mod> select)
        {
            int at = mods.Mods.IndexOf(mod);
            var row = new Grid { Margin = new Thickness(9, 9, 12, 9) };
            row.ColumnDefinitions.Add(new ColumnDefinition());
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            var left = new DockPanel { LastChildFill = true };
            var thumbnail = new Border { Visibility = Visibility.Collapsed, Margin = new Thickness(0, 0, 8, 0), VerticalAlignment = VerticalAlignment.Center };
            left.Children.Add(thumbnail);
            if (mod.Previews.Length > 0)
            {
                var owner = modPanes;
                Dispatcher.BeginInvoke(DispatcherPriority.Background, (Action)(() =>
                {
                    if (modPanes != owner) return;
                    var picture = ReadPicture(mods.Preview(mod));
                    if (picture == null) return;
                    thumbnail.Child = new Image { Width = 38, Height = 38, Stretch = Stretch.Uniform, Source = picture };
                    thumbnail.Visibility = Visibility.Visible;
                }));
            }
            var words = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
            var name = Text(ModTitle(mod), mod.IsOn ? "Text" : "Muted", 15, 4);
            name.FontWeight = FontWeights.SemiBold;
            words.Children.Add(name);
            string state = mod.Skipped != "" ? "Check files" : !mod.IsOn ? "Off" :
                mod.EmptySelection ? "No parts selected" : mod.Parts > 0 ? mod.Selected + " / " + mod.Parts + " parts" :
                mods.Clashes(mod) != "" ? "Shared files" : mod.Type != "" ? mod.Type : "On";
            words.Children.Add(Text((at + 1).ToString("00") + "    " + state, mod.Skipped != "" ? "Warn" : "Muted", 12));
            if (mod.IsOn && mod.PartWarning != "") words.Children.Add(Text(mod.PartWarning, "Warn", 12));
            left.Children.Add(words);
            var pick = new Button { Content = left, Padding = new Thickness(4, 0, 4, 0), Background = Brushes.Transparent, BorderBrush = Brushes.Transparent,
                HorizontalContentAlignment = HorizontalAlignment.Stretch, VerticalContentAlignment = VerticalAlignment.Center };
            AutomationProperties.SetName(pick, "Show details for " + ModTitle(mod));
            pick.Click += (s, e) => select(mod);
            row.Children.Add(pick);
            var controls = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(7, 0, 0, 0) };
            Grid.SetColumn(controls, 1);
            row.Children.Add(controls);
            Button move(string label, string tip, int by, bool enabled)
            {
                var button = new Button { Content = label, ToolTip = tip, IsEnabled = enabled && !mods.IsUnreadable,
                    Width = 28, Height = 26, Padding = new Thickness(0, 0, 0, 2), Margin = new Thickness(2, 0, 2, 0), FontSize = 15 };
                AutomationProperties.SetName(button, tip + ": " + mod.Name);
                button.Click += (s, e) =>
                {
                    selectedPack = mod.FileName;
                    if (Try(() => mods.Move(mod, by))) Say("Saved.");
                    Show("Mods");
                };
                return button;
            }
            var box = new CheckBox { VerticalAlignment = VerticalAlignment.Center, IsChecked = mod.IsOn, IsEnabled = !mods.IsUnreadable, HorizontalAlignment = HorizontalAlignment.Center };
            AutomationProperties.SetName(box, mod.Name);
            box.Click += (s, e) =>
            {
                selectedPack = mod.FileName;
                bool before = mod.IsOn;
                mod.IsOn = false;
                string why = "";
                var off = box.IsChecked == true ? mods.TurnOn(mod, out why) : new List<Mod>();
                if (box.IsChecked == true && !mod.IsOn)
                    Say(mod.Name + " stays off. " + why, true);
                else if (Try(mods.Save))
                    Say(off.Count > 0 ? mod.Name + " is on." + TurnedOff(off) : "Saved.");
                else
                {
                    mod.IsOn = before;
                    off.ForEach(m => m.IsOn = true);
                }
                Show("Mods");
            };
            var arrows = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 4, 0, 0) };
            arrows.Children.Add(move("\u2191", "Move up", -1, at > 0));
            arrows.Children.Add(move("\u2193", "Move down", 1, at < mods.Mods.Count - 1));
            controls.Children.Add(arrows);
            controls.Children.Add(box);
            row.SizeChanged += (s, e) =>
            {
                bool wide = row.ActualWidth >= 374;
                controls.Orientation = wide ? Orientation.Horizontal : Orientation.Vertical;
                arrows.Margin = wide ? new Thickness(0, 0, 11, 0) : new Thickness(0, 0, 0, 5);
            };
            var card = new Border { Child = row, BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(6), Margin = new Thickness(0, 0, 3, 6) };
            card.MouseLeftButtonUp += (s, e) => { if (!e.Handled) select(mod); };
            return card;
        }

        void FillDetails(Grid info, Mod mod)
        {
            var gallery = new Grid { Background = Colour("Back"), ClipToBounds = true, Margin = new Thickness(1, 1, 1, 0) };
            gallery.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(48) });
            gallery.ColumnDefinitions.Add(new ColumnDefinition());
            gallery.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(48) });
            info.Children.Add(gallery);
            var square = new Border { Width = 512, Height = 512, Background = Colour("Panel"), CornerRadius = new CornerRadius(8) };
            var frame = new Viewbox { Child = square, Stretch = Stretch.Uniform, HorizontalAlignment = HorizontalAlignment.Center,
                VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 6, 0, 6) };
            Grid.SetColumn(frame, 1);
            gallery.Children.Add(frame);
            AutomationProperties.SetAutomationId(frame, "SquarePreview");
            var count = Text("", "Muted", 11.5);
            count.HorizontalAlignment = HorizontalAlignment.Center;
            count.VerticalAlignment = VerticalAlignment.Bottom;
            count.Margin = new Thickness(0, 0, 0, 8);
            Grid.SetColumn(count, 2);
            gallery.Children.Add(count);
            var indices = Enumerable.Range(0, mod.Previews.Length).ToList();

            Button arrow(string glyph, string title, int col)
            {
                var button = new Button { Content = glyph, ToolTip = title, FontSize = 25, Padding = new Thickness(0, 0, 0, 3),
                    Width = 34, Height = 36, VerticalAlignment = VerticalAlignment.Center };
                AutomationProperties.SetName(button, title);
                Grid.SetColumn(button, col);
                gallery.Children.Add(button);
                return button;
            }
            var prev = arrow("\u2039", "Previous picture", 0);
            var next = arrow("\u203a", "Next picture", 2);
            void change(int step)
            {
                BitmapSource image = null;
                int index = Math.Max(0, indices.IndexOf(previewIndex)) + step;
                while (indices.Count > 0)
                {
                    index = (index + indices.Count) % indices.Count;
                    image = ReadPicture(mods.Preview(mod, indices[index]), 1024);
                    if (image != null) break;
                    indices.RemoveAt(index);
                    if (step < 0) --index;
                }
                prev.Visibility = next.Visibility = indices.Count > 1 ? Visibility.Visible : Visibility.Collapsed;
                count.Text = indices.Count > 1 ? (index + 1) + " / " + indices.Count : "";
                if (image != null)
                {
                    previewIndex = indices[index];
                    square.Background = new ImageBrush(image) { Stretch = Stretch.Uniform };
                    AutomationProperties.SetName(frame, ModTitle(mod) + ", picture " + (index + 1) + " of " + indices.Count);
                }
                else
                {
                    var empty = new StackPanel { VerticalAlignment = VerticalAlignment.Center, HorizontalAlignment = HorizontalAlignment.Center };
                    empty.Children.Add(new System.Windows.Shapes.Path { Data = Geometry.Parse(symbols[5]), Stretch = Stretch.Uniform,
                        Width = 148, Height = 148, StrokeThickness = 10, Stroke = Colour("Edge"), Margin = new Thickness(0, 0, 0, 26) });
                    empty.Children.Add(Text("No preview supplied", "Muted", 37));
                    square.Child = empty;
                }
            }
            prev.Click += (s, e) => change(-1);
            next.Click += (s, e) => change(1);
            change(0);

            var body = new StackPanel { Margin = new Thickness(16, 11, 16, 14) };
            var details = new ScrollViewer { Content = body, VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
                HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled };
            Grid.SetRow(details, 1);
            info.Children.Add(details);
            var title = Text(ModTitle(mod), "Text", 19, 3);
            title.FontWeight = FontWeights.SemiBold;
            body.Children.Add(title);
            string author = mod.Author == "" ? "Author unknown" : "By " + mod.Author;
            if (mod.Version != "") author += "    ·    v" + mod.Version;
            body.Children.Add(Text(author, "Accent", 13, 7));
            if (mod.Description != "") body.Children.Add(Text(mod.Description, "Text", 14, 8));
            var actions = new WrapPanel();
            if (mod.Parts > 0 && mod.Problem == "")
            {
                var choose = new Button { Content = "Choose parts", IsEnabled = !mods.IsUnreadable,
                    Padding = new Thickness(10, 4, 10, 4), Margin = new Thickness(0, 0, 8, 5) };
                AutomationProperties.SetName(choose, "Choose parts of " + mod.Name);
                choose.Click += (s, e) => Try(() => ChooseParts(mod));
                if (returnToPack == mod.FileName) choose.Loaded += (s, e) => choose.Focus();
                actions.Children.Add(choose);
            }
            if (mod.Website != "")
            {
                var link = new Button { Content = "Mod page  \u2197", ToolTip = mod.Website, Foreground = Colour("Accent"),
                    Padding = new Thickness(10, 4, 10, 4), Margin = new Thickness(0, 0, 0, 5) };
                AutomationProperties.SetName(link, "Open mod page for " + mod.Name);
                link.Click += (s, e) => Try(() => open(mod.Website));
                actions.Children.Add(link);
            }
            body.Children.Add(actions);
            if (mod.Website != "") body.Children.Add(Text(new Uri(mod.Website).IdnHost, "Muted", 12, 4));
            if (mod.PartWarning != "") body.Children.Add(Text(mod.PartWarning + " Switch off " + mod.BlockedBy + " to restore your choice.", "Warn", 13, 5));
            if (mod.Skipped != "") body.Children.Add(Text("Skipped. " + mod.Skipped, "Warn", 13, 5));
            if (mod.Features.Contains("hud")) body.Children.Add(Text("Requires widescreen and new 3D graphics on the Video page.", "Orange", 13, 5));
            foreach (string note in mods.Interactions(mod)) body.Children.Add(Text(note, "Warn", 13, 5));
            string tags = string.Join("    ·    ", new[] { mod.Type }.Concat(mod.Tags).Where(t => t != ""));
            if (tags != "") body.Children.Add(Text(tags, "Muted", 12.5, 4));
            body.Children.Add(Text(mod.FileName, "Muted", 12));
        }
    }
}
