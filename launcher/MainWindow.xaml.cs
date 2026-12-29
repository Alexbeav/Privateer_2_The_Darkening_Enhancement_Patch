using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace P2Launcher
{
    public partial class MainWindow : Window
    {
        static readonly string[] pages = { "Play", "Saves", "Video", "Gameplay", "Controls", "Mods", "Help" };
        // Draw the same navigation symbols even if a Windows icon font is missing.
        static readonly string[] symbols = {
            "M5,3 L16,10 5,17 Z",
            "M3,2 H13 L17,6 V18 H3 Z M6,2 V8 H13 V2 M6,18 V12 H14 V18",
            "M2,3 H18 V14 H2 Z M10,14 V17 M6,17 H14",
            "M2,5 H7 M11,5 H18 M2,15 H11 M15,15 H18 M7,3 H11 V7 H7 Z M11,13 H15 V17 H11 Z",
            "M6,5 Q3,5 2,10 L1,15 Q1,19 5,16 L7,13 H13 L15,16 Q19,19 19,15 L18,10 Q17,5 14,5 Z M4,9 H8 M6,7 V11 M13,10 H13.4 M15,8 H15.4",
            "M1,6 L10,1 19,6 10,11 Z M2,10 L10,14.5 18,10 M2,14 L10,18.5 18,14",
            "M18,10 A8,8 0 1 1 2,10 A8,8 0 1 1 18,10 M7.5,7 C8,4 13,4.5 12.5,7.5 C12,9.5 10,9 10,11.3 M10,14 V14.4"
        };
        readonly Game game;
        readonly ModList mods;
        readonly SaveList saves;
        /// <summary>The file of the saved game shown at the side.</summary>
        string chosenSave = "";
        /// <summary>Asks before something that cannot be undone.</summary>
        Func<string, bool> ask;
        string page = "";

        public MainWindow()
        {
            // On Proton, accelerated WPF can leave stale regions after a partial repaint.
            // This changes only the launcher. DARK.EXE renders in its own process.
            if (InlineVideo)
                System.Windows.Media.RenderOptions.ProcessRenderMode = System.Windows.Interop.RenderMode.SoftwareOnly;
            InitializeComponent();
            string[] arguments = Environment.GetCommandLineArgs();
            game = new Game(AppDomain.CurrentDomain.BaseDirectory);
            Try(game.Prepare);
            mods = new ModList(game);
            saves = new SaveList(game);
            ask = question => MessageBox.Show(this, question, Title, MessageBoxButton.YesNo) == MessageBoxResult.Yes;
            var assembly = typeof(MainWindow).Assembly;
            VersionText.Text = "v" + (assembly.GetCustomAttribute<AssemblyInformationalVersionAttribute>()?.InformationalVersion
                ?? assembly.GetName().Version.ToString());
            for (int i = 0; i < pages.Length; ++i)
            {
                string name = pages[i];
                var tab = new Button { Content = name, Style = (Style)FindResource("SectionTab"), Tag = Geometry.Parse(symbols[i]) };
                AutomationProperties.SetName(tab, name);
                tab.Click += (s, e) => Show(name);
                Tabs.Children.Add(tab);
            }
            Shell.SizeChanged += (s, e) =>
            {
                bool narrow = e.NewSize.Width < 925, shortWindow = e.NewSize.Height < 515;
                NavWidth.Width = new GridLength(narrow ? 166 : 194);
                Side.Width = narrow ? 220 : 244;
                Crest.Height = shortWindow ? 54 : 92;
                Edition.Margin = new Thickness(narrow ? 12 : 22, shortWindow ? 3 : 10,
                    narrow ? 9 : 14, shortWindow ? 8 : 15);
                Cover.Height = narrow ? 202 : 262;
                SetPageMargins();
            };
            Cover.SizeChanged += (s, e) => Wordmark.Width = Math.Min(356, Math.Max(240, e.NewSize.Width * .45));
            AllowDrop = true;
            Drop += (s, e) => { if (e.Data.GetData(DataFormats.FileDrop) is string[] files) AddMods(files); };
            Activated += (s, e) => { if (page == "Mods" || page == "Saves") Show(page); };
            string first = arguments.FirstOrDefault(a => a.StartsWith("/page:", StringComparison.OrdinalIgnoreCase));
            Show(pages.FirstOrDefault(p => first != null && p.Equals(first.Substring(6), StringComparison.OrdinalIgnoreCase)) ?? "Play");
        }

        Brush Colour(string name) => (Brush)FindResource(name);

        /// <summary>Runs something that may fail on a locked file, and shows a status message.</summary>
        bool Try(Action action)
        {
            try
            {
                action();
                return true;
            }
            catch (Exception error) when (error is IOException || error is UnauthorizedAccessException || error is System.ComponentModel.Win32Exception || error is InvalidOperationException)
            {
                Say("That did not work: " + error.Message + (error is UnauthorizedAccessException || (error as System.ComponentModel.Win32Exception)?.NativeErrorCode == 5 ?
                    " Windows does not allow changes in the game's folder. Try running the launcher as administrator." : ""), true);
                return false;
            }
        }

        void Say(string text, bool isProblem = false)
        {
            Notice.Visibility = string.IsNullOrEmpty(text) ? Visibility.Collapsed : Visibility.Visible;
            Status.Text = text;
            Status.Foreground = Colour(isProblem ? "Warn" : "Muted");
        }

        void SetPageMargins()
        {
            double gutter = Shell.ActualWidth < 925 ? 17 : 32;
            Page.Margin = new Thickness(gutter, page == "Play" ? 6 : 24, gutter, 18);
        }

        void Show(string name)
        {
            double at = name == page ? Scroll.VerticalOffset : 0;
            page = name;
            foreach (Button tab in Tabs.Children)
            {
                bool isThis = (string)tab.Content == name;
                tab.Background = isThis ? Colour("Button") : Brushes.Transparent;
                tab.BorderBrush = isThis ? Colour("Accent") : Brushes.Transparent;
                tab.Foreground = Colour(isThis ? "Accent" : "Muted");
                tab.FontWeight = isThis ? FontWeights.SemiBold : FontWeights.Normal;
                AutomationProperties.SetItemStatus(tab, isThis ? "Selected" : "");
            }
            Side.Visibility = Visibility.Collapsed;
            Page.Children.Clear();
            Cover.Visibility = name == "Play" ? Visibility.Visible : Visibility.Collapsed;
            PlayButton.IsDefault = name == "Play";
            SetPageMargins();
            if (name == "Play")
                Sky.ImageSource = Eclipse.Sky;
            else
                Page.Children.Add(new TextBlock { Text = name, FontSize = 28, FontWeight = FontWeights.SemiBold, Margin = new Thickness(0, 0, 0, 14) });
            switch (name)
            {
                case "Play": ShowPlay(); break;
                case "Saves": ShowSaves(); break;
                case "Video": ShowVideo(); break;
                case "Gameplay": ShowGameplay(); break;
                case "Controls": ShowControls(); break;
                case "Mods": Try(() => mods.Load(true)); ShowMods(); break;
                case "Help": ShowHelp(); break;
            }
            Scroll.ScrollToVerticalOffset(at);
        }

        TextBlock Text(string text, string colour = "Muted", double size = 14, double below = 0) =>
            new TextBlock { Text = text, Foreground = Colour(colour), FontSize = size, TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 0, 0, below) };

        void Heading(string text) => Page.Children.Add(new TextBlock { Text = text, Foreground = Colour("Orange"), FontSize = 15, FontWeight = FontWeights.SemiBold, Margin = new Thickness(2, 16, 0, 8) });

        /// <summary>One setting: name and explanation on the left, the switch or list on the right.</summary>
        void Row(string name, string about, FrameworkElement control)
        {
            AutomationProperties.SetName(control, name);
            AutomationProperties.SetHelpText(control, about);
            control.VerticalAlignment = VerticalAlignment.Center;
            control.Margin = new Thickness(18, 0, 0, 0);
            var grid = new Grid();
            grid.ColumnDefinitions.Add(new ColumnDefinition());
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            var words = new StackPanel();
            words.Children.Add(Text(name, "Text", 15.5));
            if (about != "")
                words.Children.Add(Text(about, "Muted", 13));
            grid.Children.Add(words);
            Grid.SetColumn(control, 1);
            grid.Children.Add(control);
            Page.Children.Add(new Border { Child = grid, Background = Colour("Panel"), BorderBrush = Colour("Line"), BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(6), Padding = new Thickness(16, 11, 16, 11), Margin = new Thickness(0, 0, 0, 7) });
        }

        void Switch(string name, string about, string section, string key, bool otherwise, bool isUserFile = false, string on = "1", string off = "0")
        {
            string file = isUserFile ? game.UserIni : game.MainIni;
            var box = new CheckBox { IsChecked = Game.Read(file, section, key, otherwise ? on : off) == on, IsEnabled = File.Exists(file) };
            box.Click += (s, e) =>
            {
                if (Try(() => Game.Write(file, section, key, box.IsChecked == true ? on : off)))
                    Say("Saved.");
                else
                    box.IsChecked = !box.IsChecked;
            };
            Row(name, box.IsEnabled ? about : about + " Start the game once to be able to change this.", box);
        }

        // On Proton a WPF popup can black out the whole Video page. The inline controls
        // never open a separate window. Windows also gets the arrows for drawing size.
        static bool InlineVideo => Type.GetType("Mono.Runtime") != null ||
            !string.IsNullOrEmpty(Environment.GetEnvironmentVariable("WINEPREFIX")) ||
            !string.IsNullOrEmpty(Environment.GetEnvironmentVariable("STEAM_COMPAT_DATA_PATH"));

        void Choice(string name, string about, IList<string> choices, int chosen, Action<int> save, bool isEnabled = true, bool arrows = false)
        {
            bool inline = page == "Video" && InlineVideo;
            string hint = isEnabled ? about : about + " Start the game once to be able to change this.";
            var value = inline ? Text(choices[chosen], "Text", 15) : null;
            var list = inline ? null : new ComboBox { ItemsSource = choices, SelectedIndex = chosen, IsEnabled = isEnabled };
            Button previous = null, next = null;
            void Refresh()
            {
                if (inline)
                    value.Text = choices[chosen];
                if (previous != null)
                {
                    previous.IsEnabled = isEnabled && chosen > 0;
                    next.IsEnabled = isEnabled && chosen + 1 < choices.Count;
                }
            }
            void Select(int index)
            {
                if (index < 0 || index >= choices.Count || !isEnabled)
                    return;
                if (Try(() => save(index)))
                {
                    chosen = index;
                    Say("Saved.");
                }
                Refresh();
            }
            if (inline || arrows)
            {
                var panel = new StackPanel { Orientation = Orientation.Horizontal };
                Button step(int by)
                {
                    var button = new Button { Content = by < 0 ? "\u2039" : "\u203a", Width = 36, FontSize = 21, Padding = new Thickness(0, 2, 0, 4) };
                    AutomationProperties.SetName(button, (by < 0 ? "Previous " : "Next ") + name);
                    button.Click += (s, e) =>
                    {
                        if (inline)
                            Select(chosen + by);
                        else
                            list.SelectedIndex = chosen + by;
                    };
                    return button;
                }
                previous = step(-1);
                next = step(1);
                FrameworkElement middle = inline ? (FrameworkElement)value : list;
                middle.Margin = new Thickness(5, 0, 5, 0);
                middle.VerticalAlignment = VerticalAlignment.Center;
                AutomationProperties.SetName(middle, name);
                if (inline)
                {
                    value.TextAlignment = TextAlignment.Center;
                    value.Width = 142;
                }
                panel.Children.Add(previous);
                panel.Children.Add(middle);
                panel.Children.Add(next);
                Refresh();
                Row(name, hint, panel);
                if (inline)
                    return;
            }
            else
                Row(name, hint, list);
            bool isBack = false;
            list.SelectionChanged += (s, e) =>
            {
                if (isBack)
                    return;
                Select(list.SelectedIndex);
                if (list.SelectedIndex == chosen)
                    return;
                isBack = true;
                list.SelectedIndex = chosen;
                isBack = false;
            };
            // The wheel scrolls the page, and does not change a setting on the way.
            list.PreviewMouseWheel += (s, e) =>
            {
                if (list.IsDropDownOpen)
                    return;
                e.Handled = true;
                Scroll.ScrollToVerticalOffset(Scroll.VerticalOffset - e.Delta);
            };
        }

        void Launch(object sender, RoutedEventArgs args)
        {
            if (page == "Play" && Try(() => game.Start().Dispose()))
                Close();
        }

        void PlaySection(string title, string link, string destination)
        {
            var bar = new DockPanel { Margin = new Thickness(0, 0, 0, 9) };
            var go = new Button { Content = link, Style = (Style)FindResource("PageLink") };
            go.Click += (s, e) =>
            {
                Show(destination);
                Tabs.Children.OfType<Button>().First(tab => (string)tab.Content == destination).Focus();
            };
            DockPanel.SetDock(go, Dock.Right);
            bar.Children.Add(go);
            bar.Children.Add(new TextBlock { Text = title, FontSize = 18, FontWeight = FontWeights.SemiBold, VerticalAlignment = VerticalAlignment.Center });
            Page.Children.Add(bar);
        }

        void ShowPlay()
        {
            PlayButton.IsEnabled = game.IsFound && game.HasPatch;
            if (!game.IsFound)
                Page.Children.Add(Text("DARK.EXE is not here. Put the launcher in the game's Windows folder, next to DARK.EXE.", "Warn", 15, 12));
            else if (!game.HasPatch)
                Page.Children.Add(Text("The enhancement patch, p2den.dll, is missing from this folder.", "Warn", 15, 12));
            if (!PlayButton.IsEnabled)
                return;
            string missing = game.MissingRuntime(), problem = "";
            if (missing != "")
                Page.Children.Add(Text("Missing beside DARK.EXE — " + missing + ". Check the original patch 0.5.1 and its libvlc pack before starting.", "Warn", 15, 12));
            if (Try(() => problem = saves.StartupProblem()) && problem != "")
                Page.Children.Add(Text(problem, "Warn", 15, 12));

            bool on(string key) => Game.Read(game.MainIni, "SPACE", key, "0") == "1";
            PlaySection("Flight display", "Video settings", "Video");
            var facts = new System.Windows.Controls.Primitives.UniformGrid { Rows = 1 };
            void Fact(string name, string value)
            {
                var cell = new StackPanel();
                cell.Children.Add(Text(name, "Muted", 13, 3));
                cell.Children.Add(Text(value, "Text", 18));
                facts.Children.Add(new Border { Child = cell, BorderBrush = Colour("Line"),
                    BorderThickness = new Thickness(facts.Children.Count == 0 ? 0 : 1, 0, 0, 0), Padding = new Thickness(17, 0, 8, 0) });
            }
            var size = SpaceSize();
            Fact("Space view", on("WIDE") ? size.Width + " × " + size.Height : "Original 4:3");
            Fact("Frame target", !on("SMOOTH") ? "30 fps" : Game.Read(game.MainIni, "SPACE", "SMOOTH_TO_SCREEN", "1") == "1" ? "Refresh rate" : "60 fps");
            Fact("Renderer", on("NEW_3D") ? "Enhanced 3D" : "Original 3D");
            Page.Children.Add(new Border { Child = facts, Background = Colour("Panel"), BorderBrush = Colour("Line"),
                BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(6), Padding = new Thickness(0, 13, 0, 13), Margin = new Thickness(0, 0, 0, 18) });

            Try(() => mods.Load());
            var active = mods.Mods.Where(m => m.IsOn && m.Skipped == "").Select(m => m.Name).ToList();
            PlaySection("Active mods  ·  " + active.Count, "Manage mods", "Mods");
            if (mods.IsUnreadable)
                Page.Children.Add(Text("All mods are off: mods.ini cannot be read.", "Warn", 14, 4));
            else if (active.Count == 0)
                Page.Children.Add(Text("No mods active. Open Mods to add a pack or switch one on.", "Muted", 14, 6));
            else
            {
                var packs = new WrapPanel();
                foreach (string name in active)
                {
                    var pack = new DockPanel { Margin = new Thickness(0, 0, 19, 7) };
                    pack.Children.Add(new System.Windows.Shapes.Ellipse { Width = 5, Height = 5, Fill = Colour("Accent"), Margin = new Thickness(0, 1, 8, 0) });
                    pack.Children.Add(Text(name, "Text", 14));
                    packs.Children.Add(pack);
                }
                Page.Children.Add(packs);
            }
            if (!on("NEW_3D") && mods.Mods.Any(m => m.IsOn && m.Skipped == "" && m.Features.Contains("hud")))
                Page.Children.Add(Text("Your flight display mod needs New 3D graphics. Enable it on the Video page.", "Warn", 14, 6));
            foreach (Mod mod in mods.Mods.Where(m => m.IsOn && m.Skipped != ""))
                Page.Children.Add(Text(mod.Name + " will be skipped. " + mod.Skipped, "Warn", 14, 4));
            Page.Children.Add(Text("For the original gameplay rules, choose Classic on the Gameplay page.", "Muted", 13));

            var shortcuts = new WrapPanel();
            void Shortcut(string keys, string action)
            {
                var pair = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 0, 22, 6) };
                pair.Children.Add(new Border { Child = Text(keys, "Text", 12), Margin = new Thickness(0, 0, 9, 0), Padding = new Thickness(7, 3, 7, 3),
                    BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(4), BorderBrush = Colour("Line"), Background = Colour("Panel") });
                var caption = Text(action, "Muted", 13);
                caption.VerticalAlignment = VerticalAlignment.Center;
                pair.Children.Add(caption);
                shortcuts.Children.Add(pair);
            }
            Shortcut("Alt + O", "Flight options");
            Shortcut("Alt + J", "Controllers");
            Shortcut("Alt + Enter", "Toggle full screen");
            Page.Children.Add(new Border { Child = shortcuts, BorderBrush = Colour("Line"), BorderThickness = new Thickness(0, 1, 0, 0),
                Margin = new Thickness(0, 20, 0, 0), Padding = new Thickness(0, 16, 0, 0) });
        }
        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        struct DEVMODE
        {
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string Device;
            public short SpecVersion, DriverVersion, Size, DriverExtra;
            public int Fields, X, Y, Orientation, FixedOutput;
            public short Color, Duplex, YResolution, TTOption, Collate;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string Form;
            public short LogPixels;
            public int BitsPerPel, Width, Height, Flags, Frequency, a, b, c, d, e, f, g, h;
        }
        [DllImport("user32", CharSet = CharSet.Unicode)]
        static extern bool EnumDisplaySettings(string device, int mode, ref DEVMODE result);

        /// <summary>The size and rate of each screen in use, for a report.</summary>
        public static IEnumerable<string> CurrentScreens()
        {
            for (int i = 1; i <= 16; i++)
            {
                var screen = new DEVMODE { Size = (short)Marshal.SizeOf(typeof(DEVMODE)) };
                if (EnumDisplaySettings(@"\\.\DISPLAY" + i, -1, ref screen))
                    yield return screen.Width + " x " + screen.Height + ", " + screen.Frequency + " Hz";
            }
        }

        const int MaxSize = 2048;
        /// <summary>The sizes the patch can draw space in (Mod_Wide.cpp). With any other it uses 1920 x 1080.</summary>
        static bool CanDraw(int width, int height) => width <= MaxSize && height <= MaxSize && height >= 480 && width * 3 >= height * 4;

        /// <summary>The size space is really drawn in, whatever the file says.</summary>
        (int Width, int Height) SpaceSize()
        {
            int read(string key, int otherwise) => int.TryParse(Game.Read(game.MainIni, "SPACE", key, ""), out int n) ? n : otherwise;
            int width = read("WIDE_WIDTH", 1920), height = read("WIDE_HEIGHT", 1080);
            return CanDraw(width, height) ? (width & ~7, height) : (1920, 1080);
        }

        /// <summary>The sizes to choose from: those of the screen, and for a finer screen the largest of its shape.</summary>
        public static List<(int Width, int Height)> SpaceSizes(IEnumerable<(int Width, int Height)> screens, (int Width, int Height) now)
        {
            var sizes = new List<(int Width, int Height)> { now, (1280, 720), (1600, 900), (1920, 1080) };
            foreach (var screen in screens.Where(s => s.Height >= 720 && s.Width > s.Height))
            {
                double by = Math.Min(1, Math.Min(MaxSize / (double)screen.Width, MaxSize / (double)screen.Height));
                sizes.Add(((int)(screen.Width * by) & ~7, (int)Math.Round(screen.Height * by) & ~1));
            }
            return sizes.Where(s => CanDraw(s.Width, s.Height)).Distinct().OrderBy(s => s.Width * s.Height).ThenBy(s => s.Width).ToList();
        }

        void ShowVideo()
        {
            var enhance = new Button { Content = "Enable enhanced graphics", Background = Colour("Button"), IsEnabled = File.Exists(game.MainIni) };
            enhance.Click += (s, e) =>
            {
                if (Try(game.EnableEnhancedGraphics))
                {
                    Show("Video");
                    Say("Enhanced graphics saved.");
                }
            };
            Row("Enhanced graphics", "Turns on widescreen, new 3D graphics and a target of 60 fps. Keeps your drawing size, controls and gameplay settings.", enhance);
            Heading("Display");
            int mode = Game.Read(game.UserIni, "MAIN", "WINDOWED", "0") == "1" ? 2 : Game.Read(game.UserIni, "MAIN", "BORDERLESS", "0") == "1" ? 1 : 0;
            Choice("Display mode", "Full screen stays on top and shrinks when you switch away. Borderless stays in place behind other windows.", new[] { "Full screen", "Borderless", "Window" }, mode, i =>
            {
                if (i < 2)
                    Game.Write(game.UserIni, "MAIN", "BORDERLESS", i.ToString());
                Game.Write(game.UserIni, "MAIN", "WINDOWED", i == 2 ? "1" : "0");
            }, File.Exists(game.UserIni));
            var now = SpaceSize();
            var screens = new List<(int Width, int Height)>();
            var screen = new DEVMODE { Size = (short)Marshal.SizeOf(typeof(DEVMODE)) };
            for (int i = 0; EnumDisplaySettings(null, i, ref screen); i++)
                screens.Add((screen.Width, screen.Height));
            var sizes = SpaceSizes(screens, now);
            Choice("Drawing size in space", "How finely widescreen space flight is drawn, at most 2048 across. The result is enlarged to fill your screen, whose own setting stays as it is. Higher is sharper, but more work for the processor.", sizes.Select(s => s.Width + " x " + s.Height).ToList(), sizes.IndexOf(now), i =>
            {
                game.WriteSpace(("WIDE_WIDTH", sizes[i].Width.ToString()), ("WIDE_HEIGHT", sizes[i].Height.ToString()));
            }, File.Exists(game.MainIni), arrows: true);
            Heading("Space flight");
            Switch("Widescreen", "Fill a wide screen in space. Rooms and menus stay 4:3.", "SPACE", "WIDE", false);
            int rate = Game.Read(game.MainIni, "SPACE", "SMOOTH", "0") != "1" ? 0 : Game.Read(game.MainIni, "SPACE", "SMOOTH_TO_SCREEN", "1") == "1" ? 2 : 1;
            Choice("Frames a second in space", "The game's own speed stays the same while the computer keeps up. The last one shows as many as your screen, up to 180: set the screen itself to 120 Hz or more in Windows.", new[] { "30", "60", "Same as the screen" }, rate, i =>
            {
                game.WriteSpace(("SMOOTH", i > 0 ? "1" : "0"), ("SMOOTH_TO_SCREEN", i == 1 ? "0" : "1"));
            }, File.Exists(game.MainIni));
            Switch("New 3D graphics", "The graphics card draws ships, planets and stations, with smooth edges and sharper surfaces.", "SPACE", "NEW_3D", false);
            Level("Flight display", "Where the panels are in widescreen: as far in as on a 4:3 screen, or in the corners of yours. The last one follows hud.ini in the game's folder, which you can change while you fly.", new[] { "Original 4:3 places", "Screen corners", "My own (hud.ini)" }, game.MainIni, "SPACE", "HUD_LAYOUT", "1");
            Switch("One weapons panel", "Guns and missiles share one list: a red lamp means it fires, the bar marks the one your keys switch. Needs one of the flight display mods.", "SPACE", "ONE_WEAPONS_PANEL", true);
            Switch("Navigation panel", "Where you are, your destination and the jumps left, in the upper left corner. Needs one of the flight display mods.", "SPACE", "NAV_PANEL", true);
            Heading("Picture");
            Switch("Smooth the cockpit gauges", "Softens the gauges when they are enlarged. Off shows square pixels.", "MAIN", "ENABLE_LINEAR_UPSCALING_HUD", true);
            Switch("Smooth rooms and menus", "The same for pictures outside space flight.", "MAIN", "ENABLE_LINEAR_UPSCALING_GUI", true);
            Heading("Films");
            Switch("Interlace lines", "Shows the original films with dark lines, as in 1996.", "MOVIES", "SHOW_ORIGINAL_MOVIES_INTERLACED", true);
            Switch("Subtitles", "Only for replacement films which come with them.", "MAIN", "SUBS_ENABLED", false);
        }

        // A setting kept as a number from 0 up.
        void Level(string name, string about, string[] choices, string file, string section, string key, string otherwise)
        {
            int now;
            if (!int.TryParse(Game.Read(file, section, key, otherwise), out now) || now < 0 || now >= choices.Length)
                now = int.Parse(otherwise);
            Choice(name, about, choices, now, i => Game.Write(file, section, key, i.ToString()));
        }

        /// <summary>What changes how the game plays, as in the game without these additions. "IsUser" is for the file with the player's own settings.
        /// The new graphics are left as they are: see the text on the Gameplay page.</summary>
        public static readonly (bool IsUser, string Section, string Key, string Value)[] Classic = Preset("0");
        public static readonly (bool IsUser, string Section, string Key, string Value)[] Standard = Preset("1");

        static (bool IsUser, string Section, string Key, string Value)[] Preset(string on)
        {
            var list = new List<(bool, string, string, string)>
            {
                (false, "SPACE", "AIM_ASSIST", "0"), (false, "SPACE", "HOSTILITY", "0"), (false, "SPACE", "WEALTH_RAISES_ENEMIES", "1"), (false, "MAIN", "SHORT_STORY_WAITS", "0"),
                (false, "MAIN", "NO_CD_UNRESTRICTED_MISSIONS", "0"),
                // The game of 1996 banks into turns, and keeps full speed after the afterburner.
                (true, "SPACE", "ALT_FLIGHT_MODE", "1"), (true, "SPACE", "MAX_SPEED_AFTER_AFTERBURNER_JUMPING", on == "0" ? "1" : "0")
            };
            list.AddRange(new[] { "GUN_RANGE_MARK", "THREAT_MARK", "DAMAGE_EFFECTS", "FLIGHT_LOG", "GATE_ROUTES", "LONG_LANDING_RANGE", "NEW_LANDING_VIEW", "SHOTS_FROM_GUNS", "FAR_OBJECTS", "SOFT_DEAD_ZONE", "HUD_LAYOUT", "ONE_WEAPONS_PANEL", "NAV_PANEL" }.Select(k => (false, "SPACE", k, on)));
            return list.ToArray();
        }

        void ShowGameplay()
        {
            Page.Children.Add(Text("Everything here can be switched on its own. The buttons set how the game plays: combat, enemies, story and flying, and with them the flight display and the soft dead zone from the other pages. They leave the new graphics as they are, here from Modern lighting to Engine glow. For the look of 1996 switch off New 3D graphics on the Video page.", "Muted", 14, 10));
            bool hasFiles = File.Exists(game.MainIni) && File.Exists(game.UserIni);
            if (!hasFiles)
                Page.Children.Add(Text("Start the game once to be able to use the buttons.", "Warn", 13));
            var presets = new WrapPanel { Margin = new Thickness(0, 0, 0, 4), IsEnabled = hasFiles };
            foreach (var preset in new[] { (Name: "Classic: play as in 1996", Values: Classic), (Name: "The patch's own choice", Values: Standard) })
            {
                var button = new Button { Content = preset.Name, Margin = new Thickness(0, 0, 8, 0) };
                button.Click += (s, e) =>
                {
                    if (Try(() => { foreach (var one in preset.Values) Game.Write(one.IsUser ? game.UserIni : game.MainIni, one.Section, one.Key, one.Value); }))
                        Say("Saved: " + preset.Name + ".");
                    Show("Gameplay");
                };
                presets.Children.Add(button);
            }
            Page.Children.Add(presets);
            Heading("Combat");
            Level("Aim assist", "Turns your shots towards the target when they would pass close to it. Large helps from furthest away.", new[] { "Off", "Small", "Medium", "Large" }, game.MainIni, "SPACE", "AIM_ASSIST", "0");
            Switch("Gun range mark", "A ring around the lead marker while your guns can reach the target. Green for all guns, yellow for some.", "SPACE", "GUN_RANGE_MARK", true);
            Switch("Danger mark", "Five bars under your target and every ship hunting you. More bars: fewer hits from its guns destroy your ship. No bars lit: no guns.", "SPACE", "THREAT_MARK", true);
            Switch("Shots start at the guns", "Yours and everyone's. Off is as in 1996: a fast ship flies into its own shots, so they seem to come out of it.", "SPACE", "SHOTS_FROM_GUNS", true);
            Switch("Modern lighting", "Shadows, softer dark sides, darker corners and glow. Explosions light up ships near them. Needs the new 3D graphics.", "SPACE", "MODERN_LIGHT", true);
            Switch("Detailed ship surfaces", "Bumps, metal, glass and lights on ships that a mod has these for. Needs modern lighting.", "SPACE", "SURFACE_MAPS", true);
            Switch("New sky", "Sharp stars, the Milky Way, and coloured clouds in six regions of the map. Needs the new 3D graphics.", "SPACE", "NEW_SKY", true);
            Switch("New sun", "A sharp sun with soft glare and lens rings. Needs the new sky.", "SPACE", "NEW_SUN", true);
            Switch("New weapon effects", "Laser bolts, hit flashes, missile flames and smoke. Needs the new 3D graphics.", "SPACE", "NEW_WEAPONS", true);
            Switch("New planets", "Planets with clouds, air and city lights. Needs the new 3D graphics and the Detailed planets mod.", "SPACE", "NEW_PLANETS", true);
            Switch("New explosions and jumps", "Fire that cools into smoke, a shockwave and burning pieces. Light where a ship jumps away, and inside jump gates. Needs the new 3D graphics.", "SPACE", "NEW_EXPLOSIONS", true);
            Switch("Guns on ships", "Shows the guns each ship carries, yours included. Needs the new 3D graphics and the Ship guns mod.", "SPACE", "SHOW_GUNS", true);
            Switch("Missiles on ships", "Shows the missiles each ship still has, yours included. Each is gone once fired. Needs the new 3D graphics.", "SPACE", "SHOW_MISSILES", true);
            Switch("New dust", "Soft streaks that show your speed. Needs the new 3D graphics.", "SPACE", "NEW_DUST", true);
            Switch("Engine glow and trails", "Every ship's engines glow with its speed and leave a short trail. Replaces the old afterburner flames. Needs the new 3D graphics.", "SPACE", "ENGINE_GLOW", true);
            Switch("Show damage on ships", "Hits on bare hull throw sparks. A failing side smokes, then burns.", "SPACE", "DAMAGE_EFFECTS", true);
            Heading("Enemies");
            Level("Hostility", "How often gangs attack by chance. Below Original only one gang comes at a time. Missions and the story are not changed.", new[] { "Original", "Calmer", "Quiet" }, game.MainIni, "SPACE", "HOSTILITY", "0");
            Switch("Flight log", "Notes who turns up near you, whether they are hostile, and what you target, in p2_flight.log in the game's folder.", "SPACE", "FLIGHT_LOG", true);
            Switch("Wealth makes enemies tougher", "As in the original. Off leaves it to your kills and the story. Changes at your next landing.", "SPACE", "WEALTH_RAISES_ENEMIES", true);
            Heading("Story and flying");
            Switch("Courses use system jumps", "The autopilot and the map take a system jump when that is shorter. Each costs 200 credits, as always.", "SPACE", "GATE_ROUTES", true);
            Switch("Ask to land from further away", "At 48 units from a planet. Off is as in 1996: 16.", "SPACE", "LONG_LANDING_RANGE", true);
            Switch("New landing flight", "The ship turns to the planet and flies there, seen from behind. Off shows the original one.", "SPACE", "NEW_LANDING_VIEW", true);
            Switch("See bases and ships from further away", "Five times as far as in 1996.", "SPACE", "FAR_OBJECTS", true);
            Switch("Short story waits", "The next part of the story comes after one minute, instead of a long wait.", "MAIN", "SHORT_STORY_WAITS", false);
            Switch("Side missions from the whole game", "Random missions are not held back by how far the story is.", "MAIN", "NO_CD_UNRESTRICTED_MISSIONS", false);
            Switch("Bank when turning", "The ship rolls into a turn. Off steers and rolls separately.", "SPACE", "ALT_FLIGHT_MODE", true, true);
            Switch("Full speed after the afterburner", "As in the original. Off returns to the speed you had set.", "SPACE", "MAX_SPEED_AFTER_AFTERBURNER_JUMPING", false, true);
        }

        void ShowControls()
        {
            Page.Children.Add(Text("Map sticks, pads, mouse buttons and keys here, without starting the game. It is the same screen as Alt+J in the game.", "Muted", 15, 14));
            bool isReady = false;
            Try(() => isReady = game.IsFound && game.HasControls());
            var open = new Button { Content = "Set up controllers and keys", FontSize = 17, Padding = new Thickness(26, 10, 26, 10), Background = Colour("Button"), HorizontalAlignment = HorizontalAlignment.Left, IsEnabled = isReady };
            open.Click += (s, e) => Try(() =>
            {
                Process process = game.Start("/controls");
                IsEnabled = false;
                Say("Opening the controller window.");
                // Only what can be seen counts: a program that starts and ends has not opened anything yet.
                bool wasSeen = false;
                var look = new System.Windows.Threading.DispatcherTimer { Interval = TimeSpan.FromMilliseconds(100) };
                look.Tick += (a, b) =>
                {
                    bool hasEnded = process.HasExited;
                    if (!hasEnded)
                    {
                        if (!wasSeen && Game.HasWindow(process))
                        {
                            wasSeen = true;
                            Say("The controller window is open.");
                        }
                        return;
                    }
                    look.Stop();
                    int code = process.ExitCode;
                    process.Dispose();
                    IsEnabled = true;
                    Activate();
                    Show("Controls");
                    // 0: closed as it should. 3: a file could not be written. See JoyConfig_Only.
                    if (code == 3)
                        Say("Not all of your controls could be saved. What could not be written is as before. The patch's log in the game's folder says which file could not be written.", true);
                    else if (code != 0 || !wasSeen)
                        Say("The controller window could not be opened" + (code != 0 ? " (code " + code + ")" : "") + ". Press Alt+J in the game instead.", true);
                    else
                        Say("The controller window is closed.");
                };
                look.Start();
            });
            Page.Children.Add(open);
            if (!isReady)
                Page.Children.Add(new Border { Margin = new Thickness(0, 10, 0, 0), Child = Text("The patch in this folder cannot do that yet. Press Alt+J in the game instead.", "Warn") });
            Heading("Flying with a stick");
            Level("Dead zone", "How far the stick moves before the ship turns. Use the least that keeps the ship still when you let go.", Enumerable.Range(0, 11).Select(i => (i * 3.125).ToString("0.#", System.Globalization.CultureInfo.InvariantCulture) + "%").ToArray(), game.UserIni, "MAIN", "DEAD_ZONE", "1");
            Switch("Soft edge of the dead zone", "Turning starts gently at the edge. Off is as before: it starts at once, and the zone is twice as wide.", "SPACE", "SOFT_DEAD_ZONE", true);
            Heading("Flying with the mouse");
            Switch("Pull back to climb", "Swaps up and down for the mouse in space.", "MOUSE", "INVERT_Y_AXIS", false, true);
            Switch("Ctrl turns faster", "With the keyboard, Ctrl speeds up turning. Off makes Ctrl slow it down.", "SPACE", "ROTATION_SPEED_KEY_REVERSE_ACTION", false, true);
        }

        const string ShortDate = "d MMM yyyy  HH:mm";
        static string Date(DateTime time, string format = ShortDate) => time.ToString(format, System.Globalization.CultureInfo.InvariantCulture);
        static string Credits(SavedGame save) => save.Credits.ToString("#,0", System.Globalization.CultureInfo.InvariantCulture);

        void ShowSaves()
        {
            if (!Try(saves.Load))
                Page.Children.Add(Text("Not all saved games can be read. See the message below.", "Warn", 14, 10));
            Page.Children.Add(Text("Every game you save is copied here on its own. Choose one to see it, or to put it back into a slot of the game.", "Muted", 14, 4));
            if (Game.Read(game.MainIni, "MAIN", "KEEP_SAVES", "1") == "0")
                Page.Children.Add(Text("KEEP_SAVES is off in p2_dark_en.ini, so copies are only made while this page is open.", "Warn", 14, 4));
            Heading("Slots in the game");
            for (int slot = 0; slot < SaveList.SlotCount; slot++)
                Page.Children.Add(saves.SlotStates[slot] == SlotState.Missing ?
                    Text("Slot " + (slot + 1) + "   " + saves.SlotFaults[slot] + ". The game may not start like this. If you have a copy of the game that was in it, choose it below and put it into this slot.", "Warn", 14, 9) : saves.Slots[slot] != null ? SaveRow(saves.Slots[slot]) : saves.SlotFaults[slot] == "" ? Text("Slot " + (slot + 1) + "   empty", "Muted", 14, 9) :
                    Text("Slot " + (slot + 1) + "   not empty, but no whole saved game: " + saves.SlotFaults[slot].TrimEnd('.') + ". " + (saves.SlotStates[slot] == SlotState.Unreadable ? "Close what else uses the file, then open this page again." : "The game may not start with it. If you have a copy of the game that was in it, choose it below and put it into this slot. The file that is there now is kept."), "Warn", 14, 9));
            if (saves.Unsure != "")
                Page.Children.Add(Text("No copy is cleaned up now, because " + saves.Unsure + ". The oldest copy may be the only good one. Once you have your game back, delete what is called \"Damaged file\" or \"Backup protection\".", "Warn", 14, 4));
            if (saves.IsGameRunning)
                Page.Children.Add(Text("The game is running, so no copy is cleaned up until you close it.", "Muted", 14, 4));
            int others = saves.Copies.Count - saves.ManagedCount;
            Heading("Copies: " + saves.ManagedCount + " of " + SaveList.MaxCopies + (saves.KeptCount > 0 ? ", " + saves.KeptCount + " always kept" : ""));
            Page.Children.Add(Text(saves.Copies.Count == 0 ? "None yet." : "The newest first. When there are more than " + SaveList.MaxCopies + ", the oldest goes. These never do: the ones you always keep, games that are in a slot, and the last one that was replaced in a slot." +
                (others == 0 ? "" : " " + others + (others == 1 ? " file here does" : " files here do") + " not count: from an earlier build, from a recovery start, or not made here. They stay until you delete them."), "Muted", 13, 8));
            foreach (SavedGame copy in saves.Copies)
                Page.Children.Add(SaveRow(copy));
            ShowSide();
        }

        IEnumerable<SavedGame> AllSaves => saves.Slots.Where(s => s != null).Concat(saves.Copies);

        FrameworkElement SaveRow(SavedGame save)
        {
            var grid = new Grid();
            foreach (double width in new[] { 1.7, 1.2, 1.4 })
                grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(width, GridUnitType.Star) });
            string where = save.Slot >= 0 ? "Slot " + (save.Slot + 1) + "   " : save.IsKept ? "\u2605  " : "";
            string[] words = { where + save.Name, save.Place, Date(save.Time) };
            for (int i = 0; i < words.Length; i++)
            {
                var word = new TextBlock { Text = words[i], FontSize = 14, Foreground = Colour(i == 0 ? "Text" : "Muted"), TextTrimming = TextTrimming.CharacterEllipsis, Margin = new Thickness(0, 0, 10, 0) };
                Grid.SetColumn(word, i);
                grid.Children.Add(word);
            }
            // Give the date its own line when the details pane takes up half the page.
            grid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            grid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            grid.SizeChanged += (s, e) =>
            {
                bool small = e.NewSize.Width < 460;
                Grid.SetColumnSpan(grid.Children[0], small ? 2 : 1);
                Grid.SetColumn(grid.Children[1], small ? 2 : 1);
                Grid.SetColumn(grid.Children[2], small ? 0 : 2);
                Grid.SetColumnSpan(grid.Children[2], small ? 3 : 1);
                Grid.SetRow(grid.Children[2], small ? 1 : 0);
            };
            bool isChosen = save.Path == chosenSave;
            var row = new Button { Content = grid, HorizontalContentAlignment = HorizontalAlignment.Stretch, Padding = new Thickness(14, 5, 8, 6), Margin = new Thickness(0, 0, 0, 4), Background = Colour(isChosen ? "Button" : "Panel"), BorderBrush = Colour(isChosen ? "Edge" : "Line"), Tag = save.Path };
            AutomationProperties.SetName(row, (save.Slot >= 0 ? "Slot " + (save.Slot + 1) : "Copy") + ": " + save.Name + ", " + save.Place + ", " + Date(save.Time));
            row.Click += (s, e) => Choose(save.Path);
            return row;
        }

        void Choose(string path)
        {
            chosenSave = path;
            foreach (Button row in Page.Children.OfType<Button>().Where(b => b.Tag is string))
            {
                row.Background = Colour((string)row.Tag == path ? "Button" : "Panel");
                row.BorderBrush = Colour((string)row.Tag == path ? "Edge" : "Line");
            }
            ShowSide();
        }

        /// <summary>The chosen saved game, beside the list so that it stays in view.</summary>
        void ShowSide()
        {
            SideContent.Children.Clear();
            Side.Visibility = Visibility.Visible;
            SavedGame save = AllSaves.FirstOrDefault(s => s.Path == chosenSave);
            if (save == null)
            {
                SideContent.Children.Add(Text("Choose a saved game to see where it is, what you fly and what you own.", "Muted", 14));
                return;
            }
            SavedGame copy = save.Slot >= 0 ? saves.CopyOf(save) : save;
            SideContent.Children.Add(new TextBlock { Text = save.Name, FontSize = 22, FontWeight = FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap });
            SideContent.Children.Add(Text(save.Slot >= 0 ? "Slot " + (save.Slot + 1) + " in the game" : !save.IsManaged ? "Not one of the counted copies. It stays until you delete it." : save.InSlots.Count > 0 ? "Copy, also in slot " + string.Join(" and ", save.InSlots.Select(s => s + 1)) : "Copy", "Orange", 13, 14));
            foreach (var fact in new[] { ("Place", save.Place), ("Ship", save.Ship), ("Credits", Credits(save)), ("Kills", save.Kills.ToString()), ("Rating", save.Rating), ("Saved", Date(save.Time, "d MMM yyyy, HH:mm")) })
            {
                SideContent.Children.Add(Text(fact.Item1, "Muted", 12.5));
                SideContent.Children.Add(Text(fact.Item2, "Text", 16.5, 9));
            }
            if (save.IsNote)
                SideContent.Children.Add(Text("This is a note, not a saved game. A slot was missing or damaged, was changed by something else, or could not be read or copied. The oldest copy may be its only good one, so none is cleaned up. Once you have what you need, delete this note.", "Warn", 13, 8));
            else if (save.Fault != "")
                SideContent.Children.Add(Text("This saved game is not complete: " + save.Fault + ". It is kept as it is, but it cannot be put into a slot.", "Warn", 13, 8));
            if (copy == null)
                return;
            void again(string said)
            {
                Show("Saves");
                Say(said);
            }
            // The files are not as they were when the list was made. It is made again, and what went wrong stays to be read.
            void refused()
            {
                string why = Status.Text;
                Show("Saves");
                Say(why, true);
            }
            void button(string text, Action press, string colour = "Panel", double above = 8)
            {
                var one = new Button { Content = text, Margin = new Thickness(0, above, 0, 0), Background = Colour(colour) };
                one.Click += (s, e) => press();
                SideContent.Children.Add(one);
            }
            if (save.Slot < 0 && save.Fault == "")
            {
                // First an empty slot, then the oldest game. One without its file or with an unknown one is only for whoever chooses it.
                var order = Enumerable.Range(0, SaveList.SlotCount).OrderBy(s => saves.SlotStates[s] == SlotState.Missing ? DateTime.MaxValue : saves.Slots[s] != null ? saves.Slots[s].Time : saves.SlotFaults[s] == "" ? DateTime.MinValue : DateTime.MaxValue).ToList();
                var slots = new ComboBox { MinWidth = 0, ItemsSource = Enumerable.Range(0, SaveList.SlotCount).Select(s => "Slot " + (s + 1) + ": " + (saves.SlotStates[s] == SlotState.Missing ? "file missing" : saves.Slots[s]?.Name ?? (saves.SlotFaults[s] == "" ? "empty" : "damaged"))).ToList(), SelectedIndex = order[0], Margin = new Thickness(0, 8, 0, 0) };
                AutomationProperties.SetName(slots, "Slot to put it in");
                SideContent.Children.Add(slots);
                // What the player sees now. The page may be read again while the question is open.
                SlotView[] seen = saves.Views.ToArray();
                button("Put into this slot", () =>
                {
                    int slot = slots.SelectedIndex;
                    string before = saves.Slots[slot]?.Name, unknown = saves.SlotIds[slot];
                    if (unknown != "" && !ask("Slot " + (slot + 1) + " holds a file that is no whole saved game (" + unknown.Split(':')[1] + " bytes): " + saves.SlotFaults[slot] + ".\n\nPut " + save.Name + " into this slot instead? The file that is there now is kept among the copies as \"Damaged file\", and no copy is cleaned up until you delete it there."))
                    {
                        Say("Nothing was changed. Slot " + (slot + 1) + " is as before.");
                        return;
                    }
                    if (Try(() => saves.PutInSlot(save, slot, seen[slot], unknown != "")))
                        again(save.Name + " is in slot " + (slot + 1) + "." + (before == null ? unknown == "" ? "" : " The file that was there is kept as \"Damaged file\"." : " " + before + " stays among the copies."));
                    else
                        refused();
                }, "Button");
            }
            if (copy.IsManaged)
                button(copy.IsKept ? "No longer always keep" : "Always keep", () =>
                {
                    bool isChosen = chosenSave == copy.Path;
                    if (!Try(() => saves.Keep(copy, !copy.IsKept)))
                    {
                        refused();
                        return;
                    }
                    if (isChosen)
                        chosenSave = copy.Path;
                    again(copy.IsKept ? "This one stays until you delete it." : "This one goes when newer ones need the room.");
                });
            if (save.Slot < 0 && (save.InSlots.Count == 0 || !save.IsManaged))
                button("Delete this copy", () =>
                {
                    if (ask("Delete " + (save.IsNote ? "this note? The oldest copies can be cleaned up again then." : "the copy of " + save.Name + " from " + Date(save.Time, "d MMM yyyy, HH:mm") + "? It cannot be brought back.")))
                    {
                        if (Try(() => saves.Delete(save)))
                            again("Deleted.");
                        else
                            refused();
                    }
                });
        }

        void ShowHelp()
        {
            bool isReady = game.IsFound && game.HasPatch, canRecover = false;
            Try(() => canRecover = isReady && game.HasOption("/recovery"));
            Heading("The game does not start or looks wrong");
            Page.Children.Add(Text("A recovery start uses the original graphics in a window, with all mods and additions off, this one time. Your settings, controller assignments and list of mods stay as they are. You can save as always. The game you save over is copied first, unless there is such a copy already or KEEP_SAVES is off. No copy is cleaned up.", "Muted", 14, 10));
            var recover = new Button { Content = "Start in recovery mode", FontSize = 17, Padding = new Thickness(26, 10, 26, 10), Background = Colour("Button"), HorizontalAlignment = HorizontalAlignment.Left, IsEnabled = canRecover };
            recover.Click += (s, e) => { if (Try(() => game.Start("/recovery").Dispose())) Close(); };
            Page.Children.Add(recover);
            if (!canRecover)
                Page.Children.Add(new Border { Margin = new Thickness(0, 10, 0, 0), Child = Text("The patch in this folder cannot do that yet.", "Warn") });
            Page.Children.Add(new Border { Margin = new Thickness(0, 10, 0, 0), Child = Text("If that works, switch your mods back on one at a time to find the one at fault. It still needs DirectX 11, as the patch always does.", "Muted", 13) });
            Heading("Tell somebody about a problem");
            Page.Children.Add(Text("A report is one text file: versions, graphics card, mods, settings, the last logs and crashes. It stays on this computer until you pass it on. Your Windows user name and the computer's name are taken out, and saved games are not in it.", "Muted", 14, 10));
            var report = new Button { Content = "Make a report", FontSize = 17, Padding = new Thickness(26, 10, 26, 10), HorizontalAlignment = HorizontalAlignment.Left };
            report.Click += (s, e) =>
            {
                string path = "";
                if (!Try(() => path = Report.Write(game, mods)))
                    return;
                Say("Report made: " + Path.GetFileName(path) + ", in the folder reports.");
                open(path);
            };
            Page.Children.Add(report);
            Page.Children.Add(new Border { Margin = new Thickness(0, 10, 0, 0), Child = Text("Make it right after the problem. The logs of the last four starts are kept.", "Muted", 13) });
        }

        // Let Windows use the player's default browser or file viewer.
        Action<string> open = path => Process.Start(new ProcessStartInfo(path) { UseShellExecute = true })?.Dispose();

        void OpenRepository(object sender, RoutedEventArgs e)
        {
            const string repository = "https://github.com/Alexbeav/Privateer_2_The_Darkening_Enhancement_Patch";
            try
            {
                open(repository);
            }
            catch (Exception error) when (error is System.ComponentModel.Win32Exception || error is InvalidOperationException ||
                                          error is IOException || error is UnauthorizedAccessException)
            {
                Say("Could not open a browser. Visit " + repository, true);
            }
        }

        static string TurnedOff(List<Mod> off)
        {
            return off.Count == 0 ? "" : " " + string.Join(" and ", off.Select(m => m.Name)) + (off.Count == 1 ? " is" : " are") + " now off, because they cannot be on together.";
        }

        void AddMods(IEnumerable<string> files)
        {
            foreach (string file in files)
            {
                if (!file.EndsWith(".p2mod", StringComparison.OrdinalIgnoreCase))
                {
                    Say(Path.GetFileName(file) + " is not a .p2mod file.", true);
                    continue;
                }
                string target = Path.Combine(game.ModsFolder, Path.GetFileName(file));
                if (File.Exists(target) && MessageBox.Show(this, Path.GetFileName(file) + " is already installed. Replace it?", Title, MessageBoxButton.YesNo) != MessageBoxResult.Yes)
                    continue;
                List<Mod> off = null;
                if (Try(() => off = mods.Add(file)))
                    Say("Added " + Path.GetFileName(file) + "." + TurnedOff(off));
            }
            Show("Mods");
        }

        string returnToPack;

        void ShowMods()
        {
            Page.Children.Add(Text("Changes apply the next time the game starts. If two mods change the same thing, the lower one wins.", "Muted", 14, 12));
            var bar = new WrapPanel { Margin = new Thickness(0, 0, 0, 12) };
            var add = new Button { Content = "Add a mod", Margin = new Thickness(0, 0, 8, 0) };
            add.Click += (s, e) =>
            {
                var ask = new Microsoft.Win32.OpenFileDialog { Filter = "Privateer 2 mods|*.p2mod", Multiselect = true };
                if (ask.ShowDialog(this) == true)
                    AddMods(ask.FileNames);
            };
            var folder = new Button { Content = "Open the mods folder" };
            folder.Click += (s, e) => Try(() => { Directory.CreateDirectory(game.ModsFolder); Process.Start("explorer.exe", "\"" + game.ModsFolder + "\"").Dispose(); });
            bar.Children.Add(add);
            bar.Children.Add(folder);
            Page.Children.Add(bar);
            if (mods.IsUnreadable)
                Page.Children.Add(Text("All mods are off, because mods.ini cannot be read. It is left as it is. Close what is using it, or delete it to start a new list: " + game.ModsIni, "Warn", 14, 10));
            if (mods.Mods.Count == 0)
                Page.Children.Add(Text("No mods yet. Drop a .p2mod file on this window to add one.", "Text", 15));
            foreach (Mod mod in mods.Mods)
                Page.Children.Add(ModCard(mod));
        }

        // A separate view keeps the list wide enough to read even on a small screen. Nothing is
        // written while browsing. Returning to the Mods page without Apply discards this selection.
        void ChooseParts(Mod mod)
        {
            var labels = mods.Parts(mod, out var off);
            var order = labels.Keys.OrderBy(id => labels[id], StringComparer.CurrentCultureIgnoreCase).ThenBy(id => id).ToList();
            var selection = order;
            const int pageSize = 16;
            int first = 0;
            double savedScroll = Scroll.VerticalOffset;
            page = "Mod contents";
            Page.Children.Clear();
            Scroll.ScrollToTop();
            Page.Children.Add(Text(mod.Name, "Text", 23, 4));
            Page.Children.Add(Text("Choose what to use from this pack. Shared files stay on while any selected part needs them. Apply saves your choices for the next start.", "Muted", 14, 8));
            if (!mod.IsOn)
                Page.Children.Add(Text("This pack is off. You can choose its contents now and switch it on later.", "Warn", 14, 8));
            var bar = new WrapPanel();
            Button action(string name, Action use)
            {
                var button = new Button { Content = name, Padding = new Thickness(13, 6, 13, 6), Margin = new Thickness(0, 0, 7, 6) };
                button.Click += (s, e) => use();
                bar.Children.Add(button);
                return button;
            }
            void back()
            {
                returnToPack = mod.FileName;
                try { Show("Mods"); }
                finally { returnToPack = null; }
                Scroll.ScrollToVerticalOffset(savedScroll);
            }
            var count = Text("", "Orange", 14, 8);
            var rows = new StackPanel();
            var search = new TextBox
            {
                Margin = new Thickness(0, 0, 0, 10), Padding = new Thickness(9, 6, 9, 6), MaxLength = 100,
                Background = Colour("Panel"), BorderBrush = Colour("Edge"), Foreground = Colour("Text"), CaretBrush = Colour("Text")
            };
            AutomationProperties.SetName(search, "Filter parts");
            void updateCount() => count.Text = (order.Count - off.Count) + " of " + order.Count + " selected" +
                (selection.Count == 0 ? "   ·   No matches" : "   ·   Showing " + (first + 1) + "–" + Math.Min(selection.Count, first + pageSize) + " of " + selection.Count);
            action("Apply", () =>
            {
                List<Mod> rivals = null;
                if (!Try(() => rivals = mods.ApplyParts(mod, labels, off)))
                    return;
                Say("Saved " + (order.Count - off.Count) + " of " + order.Count + " parts." + TurnedOff(rivals));
                back();
            }).Background = Colour("Button");
            action("Cancel", back);
            Button previous = null, next = null;
            action("All on", () => { off.Clear(); redraw(); });
            action("All off", () => { off.UnionWith(order); redraw(); });
            previous = action("Previous", () => { first -= pageSize; redraw(); });
            next = action("Next", () => { first += pageSize; redraw(); });
            // Limit live WPF controls even if a large pack has thousands of labels.
            void redraw()
            {
                previous.IsEnabled = first > 0;
                next.IsEnabled = first + pageSize < selection.Count;
                rows.Children.Clear();
                foreach (string id in selection.Skip(first).Take(pageSize))
                {
                    var row = new DockPanel { Margin = new Thickness(0, 2, 0, 2) };
                    var box = new CheckBox { IsChecked = !off.Contains(id), VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 14, 0) };
                    AutomationProperties.SetName(box, labels[id] + " (" + id + ")");
                    box.Click += (s, e) =>
                    {
                        if (box.IsChecked == true)
                            off.Remove(id);
                        else
                            off.Add(id);
                        updateCount();
                    };
                    row.Children.Add(box);
                    var label = Text(labels[id], "Text", 15);
                    label.VerticalAlignment = VerticalAlignment.Center;
                    label.ToolTip = id;
                    row.Children.Add(label);
                    rows.Children.Add(row);
                }
                updateCount();
            }
            search.TextChanged += (s, e) =>
            {
                string find = search.Text.Trim();
                selection = order.Where(id => labels[id].IndexOf(find, StringComparison.OrdinalIgnoreCase) >= 0 ||
                    id.IndexOf(find, StringComparison.OrdinalIgnoreCase) >= 0).ToList();
                first = 0;
                redraw();
            };
            Page.Children.Add(bar);
            Page.Children.Add(Text("Filter by name or ID. All on and All off affect the whole pack.", "Muted", 13, 4));
            search.Loaded += (s, e) => search.Focus();
            Page.Children.Add(search);
            Page.Children.Add(count);
            Page.Children.Add(rows);
            redraw();
        }

        FrameworkElement ModCard(Mod mod)
        {
            var grid = new Grid();
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            grid.ColumnDefinitions.Add(new ColumnDefinition());
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            // Read once the page is there, one after another. Only the small picture is kept, and only while the page is shown.
            Dispatcher.BeginInvoke(System.Windows.Threading.DispatcherPriority.Background, (Action)(() =>
            {
                if (page != "Mods" || !mods.Mods.Contains(mod))
                    return;
                var picture = ReadPicture(mods.Preview(mod));
                if (picture != null)
                    grid.Children.Add(new Image { Source = picture, Width = 128, MaxHeight = 80, Margin = new Thickness(0, 0, 16, 0), VerticalAlignment = VerticalAlignment.Top });
            }));
            var words = new StackPanel();
            words.Children.Add(Text((mod.Name + "  " + mod.Version).Trim(), mod.IsOn ? "Text" : "Muted", 16.5));
            words.Children.Add(Text((mod.Author == "" ? "" : "by " + mod.Author + ",  ") + mod.FileName, "Muted", 12.5, 3));
            if (mod.Type != "" || mod.Tags.Count > 0)
            {
                var labels = new WrapPanel { Margin = new Thickness(0, 0, 0, 5) };
                foreach (string label in new[] { mod.Type }.Where(t => t != "").Concat(mod.Tags))
                {
                    bool isType = labels.Children.Count == 0 && mod.Type != "";
                    labels.Children.Add(new Border
                    {
                        Child = new TextBlock { Text = label, FontSize = 11.5, Foreground = Colour(isType && mod.IsOn ? "Text" : "Muted"), MaxWidth = 200, TextTrimming = TextTrimming.CharacterEllipsis },
                        Background = Colour(isType ? "Button" : "Panel"), BorderBrush = Colour("Edge"), BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(3), Padding = new Thickness(8, 1, 8, 2), Margin = new Thickness(0, 0, 6, 3)
                    });
                }
                words.Children.Add(labels);
            }
            if (mod.Description != "")
                words.Children.Add(Text(mod.Description, mod.IsOn ? "Text" : "Muted", 13.5));
            if (mod.Features.Contains("hud"))
                words.Children.Add(Text("Needs widescreen and new 3D graphics. Both are on the Video page.", "Orange", 13));
            string clash = mods.Clashes(mod);
            if (mod.Skipped != "")
                words.Children.Add(Text("This mod will be skipped. " + mod.Skipped, "Warn", 13));
            else if (clash != "")
                words.Children.Add(Text(clash, "Warn", 13));
            if (mod.Parts > 0 && mod.Problem == "")
            {
                var parts = new WrapPanel { Margin = new Thickness(0, 7, 0, 0) };
                var choose = new Button { Content = "Choose parts", IsEnabled = !mods.IsUnreadable, Padding = new Thickness(10, 4, 10, 4), Margin = new Thickness(0, 0, 9, 0) };
                AutomationProperties.SetName(choose, "Choose parts of " + mod.Name);
                choose.Click += (s, e) => Try(() => ChooseParts(mod));
                if (returnToPack == mod.FileName)
                    choose.Loaded += (s, e) => choose.Focus();
                parts.Children.Add(choose);
                var count = Text(mod.Selected + " of " + mod.Parts + " selected", "Muted", 13);
                count.VerticalAlignment = VerticalAlignment.Center;
                parts.Children.Add(count);
                words.Children.Add(parts);
            }
            Grid.SetColumn(words, 1);
            grid.Children.Add(words);

            var side = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(16, 0, 0, 0) };
            int at = mods.Mods.IndexOf(mod);
            Button arrow(string text, string name, int by, bool isEnabled)
            {
                var button = new Button { Content = text, Padding = new Thickness(11, 3, 11, 3), Margin = new Thickness(0, 0, 6, 0), IsEnabled = isEnabled, ToolTip = name };
                AutomationProperties.SetName(button, name + ": " + mod.Name);
                button.Click += (s, e) => { if (Try(() => mods.Move(mod, by))) Say("Saved."); Show("Mods"); };
                return button;
            }
            side.Children.Add(arrow("\u2191", "Move up", -1, at > 0));
            side.Children.Add(arrow("\u2193", "Move down", 1, at < mods.Mods.Count - 1));
            var box = new CheckBox { IsChecked = mod.IsOn, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(8, 0, 0, 0) };
            AutomationProperties.SetName(box, mod.Name);
            box.Click += (s, e) =>
            {
                mod.IsOn = false;
                string why = "";
                var off = box.IsChecked == true ? mods.TurnOn(mod, out why) : new List<Mod>();
                if (box.IsChecked == true && !mod.IsOn)
                    Say(mod.Name + " stays off. " + why, true);
                else if (Try(mods.Save))
                    Say(off.Count > 0 ? mod.Name + " is on." + TurnedOff(off) : "Saved.");
                else
                {
                    mod.IsOn = !mod.IsOn;
                    off.ForEach(m => m.IsOn = true);
                }
                Show("Mods");
            };
            side.Children.Add(box);
            Grid.SetColumn(side, 2);
            grid.Children.Add(side);
            return new Border { Child = grid, Background = Colour("Panel"), BorderBrush = Colour(mod.IsOn ? "Edge" : "Line"), BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(6), Padding = new Thickness(16, 12, 16, 12), Margin = new Thickness(0, 0, 0, 8) };
        }

        static BitmapSource ReadPicture(byte[] data)
        {
            if (data == null)
                return null;
            try
            {
                var picture = new BitmapImage();
                picture.BeginInit();
                picture.StreamSource = new MemoryStream(data);
                // The longer side, so that a very tall picture is not large either. The size was checked before.
                if (data[16] * 16777216L + data[17] * 65536 + data[18] * 256 + data[19] >= data[20] * 16777216L + data[21] * 65536 + data[22] * 256 + data[23])
                    picture.DecodePixelWidth = 256;
                else
                    picture.DecodePixelHeight = 256;
                picture.CacheOption = BitmapCacheOption.OnLoad;
                picture.EndInit();
                return picture;
            }
            catch (Exception error) when (error is NotSupportedException || error is IOException || error is ArgumentException || error is FormatException)
            {
                return null;
            }
        }
    }
}
