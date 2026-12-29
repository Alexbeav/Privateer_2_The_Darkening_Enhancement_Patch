using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;

namespace P2Setup
{
    public partial class MainWindow : Window
    {
        Copy chosen;
        List<Copy> copies = new List<Copy>();
        bool filling, busy, review, finished;

        public MainWindow()
        {
            InitializeComponent();
            Product.Text = "Enhancement Patch    /    Setup    ·    " + Package.Version;
            Sky.ImageSource = P2Launcher.Eclipse.Sky;
            Height = Math.Min(Height, SystemParameters.WorkArea.Height - 10);
            Width = Math.Min(Width, SystemParameters.WorkArea.Width - 10);
            Loaded += async (s, e) =>
            {
                string[] args = Environment.GetCommandLineArgs().Skip(1).ToArray();
                string path = args.Length == 1 ? args[0] :
                    args.Length == 2 && args[0].Equals("-Game", StringComparison.OrdinalIgnoreCase) ? args[1] : null;
                if (path == null) await Scan(); else await Validate(path);
            };
            Closing += (s, e) => { if (busy && review) e.Cancel = true; };
        }

        void Activity(bool value)
        {
            busy = value;
            SelectPage.IsEnabled = !value;
            Previous.IsEnabled = !(value && review);
            Proceed.IsEnabled = !value && chosen != null && (chosen.CanInstall || chosen.CanRestore);
            Progress.Visibility = value ? Visibility.Visible : Visibility.Collapsed;
            Progress.IsIndeterminate = value;
        }

        void Message(string text, bool warn = false)
        {
            Status.Text = text;
            Status.Foreground = (Brush)FindResource(warn ? "Gold" : "Faint");
        }

        void Select(Copy entry)
        {
            chosen = entry;
            filling = true;
            Games.SelectedItem = entry;
            Location.Text = entry?.Folder ?? "";
            Location.CaretIndex = Location.Text.Length;
            filling = false;
            Proceed.Content = entry?.CanRestore == true ? "Review rollback" : "Review installation";
            Proceed.IsEnabled = !busy && (entry?.CanInstall == true || entry?.CanRestore == true);
            if (entry == null)
                Message(copies.Count == 0 ? "No registered copy found. Browse to your game folder or paste its path." :
                    "Select the copy you want to use, or enter another folder.");
            else
                Message(entry.Message, !entry.CanInstall);
        }

        async Task Scan()
        {
            Activity(true);
            Message("Looking for Steam and GOG installations…");
            try
            {
                copies = await Task.Run(Discovery.Scan);
                Games.ItemsSource = copies;
                Select(copies.Count == 1 ? copies[0] : null);
            }
            catch (Exception ex) { chosen = null; Message("Scan failed. Choose your folder manually. " + ex.Message, true); }
            finally { Activity(false); }
        }

        async Task Validate(string input)
        {
            Activity(true);
            Message("Checking the selected folder…");
            try
            {
                var copy = await Task.Run(() => Discovery.Check(input));
                int index = copies.FindIndex(c => string.Equals(c.Folder, copy.Folder, StringComparison.OrdinalIgnoreCase));
                if (index >= 0)
                {
                    copy.Store = copies[index].Store;
                    copies[index] = copy;
                    Games.Items.Refresh();
                }
                Select(copy);
            }
            catch (Exception ex) { chosen = null; Message(ex.Message, true); }
            finally { Activity(false); }
        }

        void Selected(object sender, SelectionChangedEventArgs args)
        {
            if (!busy && !filling && Games.SelectedItem is Copy copy) Select(copy);
        }

        void Typed(object sender, TextChangedEventArgs args)
        {
            if (filling || !IsInitialized) return;
            chosen = null;
            Games.UnselectAll();
            Proceed.IsEnabled = false;
            Proceed.Content = "Review installation";
            Message("Press Check to verify this folder.");
        }

        async void LocationKey(object sender, KeyEventArgs e)
        {
            if (!busy && e.Key == Key.Return) { e.Handled = true; await Validate(Location.Text); }
        }
        async void CheckTyped(object sender, RoutedEventArgs e) => await Validate(Location.Text);
        async void ScanAgain(object sender, RoutedEventArgs e) => await Scan();

        async void Pick(object sender, RoutedEventArgs e)
        {
            using (var dialog = new System.Windows.Forms.FolderBrowserDialog {
                Description = "Choose Privateer 2 or its Windows folder", ShowNewFolderButton = false })
            {
                if (dialog.ShowDialog() == System.Windows.Forms.DialogResult.OK)
                    await Validate(dialog.SelectedPath);
            }
        }

        void Back(object sender, RoutedEventArgs e)
        {
            if (!review) { Close(); return; }
            if (busy) return;
            review = false;
            ReviewPage.Visibility = Visibility.Collapsed;
            SelectPage.Visibility = Visibility.Visible;
            Previous.Content = "Cancel";
            Select(chosen);
            View.ScrollToTop();
        }

        // A double-click on Review must never double as confirmation.
        void GuardSecondClick(object sender, MouseButtonEventArgs e)
        {
            if (e.ClickCount > 1) e.Handled = true;
        }

        async void Continue(object sender, RoutedEventArgs e)
        {
            if (busy) return;
            if (finished) { Close(); return; }
            if (chosen == null || !(chosen.CanInstall || chosen.CanRestore)) return;
            bool restore = chosen.CanRestore;
            if (!review)
            {
                review = true;
                SelectPage.Visibility = Visibility.Collapsed;
                ReviewPage.Visibility = Visibility.Visible;
                Question.Text = restore ? "Restore the previous files?" : "Install the enhancement patch?";
                ReviewStore.Text = chosen.Heading;
                ReviewPath.Text = chosen.Folder;
                Explanation.Text = restore
                    ? "Setup checks the backup and restores the previous program files. Later saves and settings stay in place."
                    : "Setup installs the launcher and patch in this folder. It keeps replaced files and copies of settings in " +
                      Package.Backup + ". Keep this installer to go back. The game, movies and optional mod packs are separate.";
                Message("Close the game and launcher first. Keep an independent backup of your saves.");
                Previous.Content = "Back";
                Proceed.Content = restore ? "Restore previous files" : "Install build " + typeof(Package).Assembly.GetName().Version.Revision;
                View.ScrollToTop();
                Previous.Focus();
                return;
            }

            Activity(true);
            Message(restore ? "Checking the backup and restoring files…" : "Checking the package and installing files…");
            try
            {
                string output = await Task.Run(() => Package.Apply(chosen.Folder, restore));
                Question.Text = restore ? "Previous files restored" : "Installation verified";
                Explanation.Text = restore ? "Keep the backup until you have checked your game. Before installing this build again, give the backup a different name."
                    : "Open P2Launcher.exe in this folder to check your saves and start playing. Run this installer again to restore the previous files.";
                Message(output);
            }
            catch (Exception error)
            {
                Question.Text = "Setup could not confirm completion";
                Explanation.Text = "Keep the backup and read the message below before starting the game. If installation was interrupted, reopen setup to check the rollback option.";
                Message(error.Message, true);
            }
            finally
            {
                finished = true;
                Previous.Visibility = Visibility.Collapsed;
                Proceed.Content = "Close";
                Activity(false);
                View.ScrollToTop();
            }
        }
    }
}
