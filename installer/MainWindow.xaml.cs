using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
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
        CopyPlan plan;
        CancellationTokenSource copying;
        string suggested;
        bool CanProceed => chosen?.CanRestore == true || plan?.Fits == true;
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
            Proceed.IsEnabled = !value && (finished || CanProceed);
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
            bool restore = entry?.CanRestore == true;
            if (entry?.CanInstall == true && entry.Registration != null)
            {
                ThroughStore.IsEnabled = true;
                ThroughStore.Content = "Integrate with " + entry.Registration.Client;
            }
            else
            {
                ThroughStore.IsEnabled = false;
                ThroughStore.Content = "Store integration";
            }
            if (!ReferenceEquals(entry, reviewedSource)) Separate.IsChecked = true;
            reviewedSource = entry;
            DestinationPanel.Visibility = restore ? Visibility.Collapsed : Visibility.Visible;
            if (string.IsNullOrWhiteSpace(Destination.Text) || Destination.Text == suggested)
            {
                string edition = entry?.Store == "GOG" || entry?.Store == "Steam" ? entry.Store : "Enhanced";
                suggested = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile),
                    "Games", "Privateer 2 - " + edition);
                Destination.Text = suggested;
            }
            filling = false;
            Proceed.Content = entry?.CanRestore == true ? "Review rollback" : "Review installation";
            UpdateDestination();
        }

        Copy reviewedSource;

        void ModeChanged(object sender, RoutedEventArgs e)
        {
            if (IsInitialized && !busy && !review && !filling) UpdateDestination();
        }

        void UpdateDestination()
        {
            plan = null;
            bool integrated = ThroughStore.IsEnabled && ThroughStore.IsChecked == true;
            TargetFields.Visibility = integrated ? Visibility.Collapsed : Visibility.Visible;
            ModeNote.Text = integrated
                ? "This changes the store installation. Setup backs up the replaced files. Store updates can undo the patch."
                : "Install to a new or empty folder. Your original stays unchanged.";
            ModeNote.Foreground = (Brush)FindResource(integrated ? "Gold" : "Faint");
            Space.Text = "Choose a source to calculate disk space.";
            Space.Foreground = (Brush)FindResource("Cyan");
            if (chosen == null)
                Message(copies.Count == 0 ? "Browse to your game folder or paste its path." :
                    "Select a game above or enter another folder, then check the destination.");
            else if (!chosen.CanInstall)
                Message(chosen.Message, !chosen.CanRestore);
            else
            {
                try
                {
                    plan = new CopyPlan(chosen, Destination.Text, integrated);
                    Space.Text = plan.Space;
                    if (!plan.Fits) Space.Foreground = (Brush)FindResource("Gold");
                    Message(plan.Fits ? chosen.Message : "Not enough space. Choose a different drive.", !plan.Fits);
                }
                catch (Exception ex)
                {
                    Space.Text = integrated ? "Store folder unavailable" : "Game files to copy   ·   " + CopyPlan.Size(chosen.CopyBytes);
                    Message(ex.Message, true);
                }
            }
            Proceed.IsEnabled = !busy && CanProceed;
        }

        void DestinationChanged(object sender, TextChangedEventArgs args)
        {
            if (!filling && IsInitialized && !busy && !review) UpdateDestination();
        }

        void PickDestination(object sender, RoutedEventArgs e)
        {
            using (var dialog = new System.Windows.Forms.FolderBrowserDialog {
                Description = "Select an empty folder for the enhanced game, or create one here.",
                ShowNewFolderButton = true })
            {
                if (dialog.ShowDialog() == System.Windows.Forms.DialogResult.OK)
                    Destination.Text = dialog.SelectedPath;
            }
        }

        async Task Scan()
        {
            plan = null;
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
            plan = null;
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
            plan = null;
            Games.UnselectAll();
            ThroughStore.IsEnabled = false;
            Separate.IsChecked = true;
            TargetFields.Visibility = Visibility.Visible;
            DestinationPanel.Visibility = Visibility.Visible;
            Space.Text = "Check the source again to update disk space.";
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
            if (busy && copying != null)
            {
                copying.Cancel();
                Previous.IsEnabled = false;
                return;
            }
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
            if (chosen == null || !CanProceed) return;
            bool restore = chosen.CanRestore;
            bool integrated = !restore && plan.Integrated;
            if (!review)
            {
                UpdateDestination();
                if (!CanProceed) return;
                review = true;
                SelectPage.Visibility = Visibility.Collapsed;
                ReviewPage.Visibility = Visibility.Visible;
                Question.Text = restore ? "Restore the previous files?" : integrated ?
                    "Patch the " + plan.Client + " installation?" : "Install a separate enhanced copy?";
                ReviewStore.Text = restore || integrated ? chosen.Heading : "Read from   ·   " + chosen.Heading;
                ReviewSource.Text = restore ? "" : chosen.Folder;
                ReviewSource.Visibility = restore || integrated ? Visibility.Collapsed : Visibility.Visible;
                TargetLabel.Text = restore ? "Restore in" : integrated ? "Update this installation in place" : "Install to";
                ReviewPath.Text = restore ? chosen.Folder : plan.Destination;
                ReviewSpace.Text = restore ? "" : plan.Space;
                Explanation.Text = restore
                    ? "Setup checks the backup and restores the previous program files. Later saves and settings stay in place."
                    : integrated ? "The original Windows game folder will change. Setup keeps the replaced files in " + Package.Backup +
                        ". Back up player data separately. Start a Windows edition through " + plan.Client +
                        " for store features. Store updates or repair may replace the patch."
                    : "Setup copies the game, films, local save slots and controls, then installs the launcher and patch in the new folder. The original stays unchanged. Mod packs and backup history stay behind.";
                Message("Close the game and launcher before continuing.");
                Previous.Content = "Back";
                Proceed.Content = restore ? "Restore previous files" : integrated ? "Patch " + chosen.Store + " installation" : "Install build " + typeof(Package).Assembly.GetName().Version.Revision;
                View.ScrollToTop();
                Previous.Focus();
                return;
            }

            Activity(true);
            Message(restore ? "Checking the backup and restoring files…" : "Rechecking the game and available disk space…");
            try
            {
                string output;
                if (restore) output = await Task.Run(() => Package.Apply(chosen.Folder, true));
                else if (integrated) output = await Task.Run(() => plan.Install(null, CancellationToken.None));
                else
                {
                    copying = new CancellationTokenSource();
                    Previous.Content = "Cancel copy";
                    Previous.IsEnabled = true;
                    var progress = new Progress<long>(done =>
                    {
                        if (finished || copying == null || copying.IsCancellationRequested) return;
                        bool patching = done >= chosen.CopyBytes;
                        Progress.IsIndeterminate = patching;
                        Progress.Maximum = chosen.CopyBytes;
                        Progress.Value = done;
                        Previous.IsEnabled = !patching;
                        Message(patching ? "Verifying the copy and installing the patch…" :
                            "Copying game files   ·   " + CopyPlan.Size(done) + " of " + CopyPlan.Size(chosen.CopyBytes));
                    });
                    output = await Task.Run(() => plan.Install(progress, copying.Token));
                }
                Question.Text = restore ? "Previous files restored" : "Installation verified";
                TargetLabel.Text = restore ? "Restored in" : "Installed in";
                ReviewSpace.Text = "";
                Explanation.Text = restore ? "Keep the backup until you have checked your game."
                    : integrated ? "Use P2Launcher.exe for settings and mods. Start a Windows edition from " + plan.Client +
                        " or use the store button in the launcher. Reopen Setup to roll back the patch."
                    : "Start P2Launcher.exe here. Saves and controls are local to this copy. To roll back the patch, browse to this new folder in Setup.";
                Message(restore || integrated ? output : "Your original installation is unchanged.");
            }
            catch (OperationCanceledException)
            {
                Question.Text = "Copy cancelled";
                Explanation.Text = "Setup removed the partial copy. The original game is unchanged.";
                Message("Close Setup and run it again when you are ready.");
            }
            catch (Exception error)
            {
                Question.Text = "Setup could not confirm completion";
                Explanation.Text = restore || integrated ? "Keep the backup and read the message below before starting the game."
                    : "The original game is unchanged. Check the message below before retrying.";
                Message(error.Message, true);
            }
            finally
            {
                copying?.Dispose();
                copying = null;
                finished = true;
                Previous.Visibility = Visibility.Collapsed;
                Proceed.Content = "Close";
                Activity(false);
                View.ScrollToTop();
            }
        }
    }
}
