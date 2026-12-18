// SPDX-License-Identifier: GPL-3.0-only
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Web.Script.Serialization;
using System.Windows.Forms;

namespace MajinOverlay
{
    public sealed class SessionMenu : Form
    {
        private static readonly Color Background = Color.FromArgb(19, 31, 25);
        private static readonly Color Surface = Color.FromArgb(31, 49, 38);
        private static readonly Color Accent = Color.FromArgb(136, 200, 136);
        private static readonly Color Foreground = Color.FromArgb(231, 240, 226);

        private readonly Process game;
        private readonly string configPath;
        private readonly string upscaleControl;
        private readonly Dictionary<string, object> phrases;
        private readonly JavaScriptSerializer json = new JavaScriptSerializer();
        private readonly System.Windows.Forms.Timer monitor;
        private IntPtr gameWindow;
        private bool monitoringKey;
        private bool keyWasDown;

        private readonly ComboBox output, scale, antiAliasing, rendering, speed, input;
        private readonly CheckBox fullscreen, vsync;
        private readonly NumericUpDown sensitivity;
        private readonly Label status;
        private readonly ComboBox upscaling;
        private readonly Button applyUpscaling;
        private readonly Label upscaleStatus;
        private static readonly string[] UpscaleKeys = { "Off", "FSR31", "XeSS" };
        private static readonly string[] UpscaleCaptions = { "Off", "FSR 3.1", "XeSS-SR" };
        private static readonly string[] WindowSizes = { "1280x720", "1920x1080", "2560x1440", "3840x2160" };
        private static readonly string[] RenderingKeys = { "Default", "ROV", "RTV" };
        private long requestNumber;
        private DateTime nextUpscalePoll;
        private DateTime upscaleDeadline;

        [DllImport("user32.dll")]
        private static extern short GetAsyncKeyState(int virtualKey);
        [DllImport("user32.dll")]
        private static extern uint GetWindowThreadProcessId(IntPtr window, out uint processId);
        [DllImport("user32.dll")]
        private static extern IntPtr GetForegroundWindow();
        [DllImport("user32.dll")]
        private static extern bool SetForegroundWindow(IntPtr window);
        [DllImport("user32.dll")]
        private static extern bool GetWindowRect(IntPtr window, out WindowRect bounds);

        [StructLayout(LayoutKind.Sequential)]
        private struct WindowRect
        {
            public int Left, Top, Right, Bottom;
        }

        private sealed class GameOwner : IWin32Window
        {
            public GameOwner(IntPtr handle) { Handle = handle; }
            public IntPtr Handle { get; private set; }
        }

        // The launcher can already be inside a WinForms modal loop. Keep this
        // form and its hotkey on their own STA, and tie their lifetime to this game.
        public static void WaitForGame(Process game, string configPath, string sessionJson, bool allow60,
            string upscaleControl, string translationsPath)
        {
            if (game.HasExited)
                return;

            Exception failure = null;
            var thread = new Thread(delegate()
            {
                try
                {
                    using (var menu = new SessionMenu(game, configPath, sessionJson, allow60,
                        upscaleControl, translationsPath))
                        Application.Run();
                }
                catch (Exception error)
                {
                    failure = error;
                }
            });
            thread.IsBackground = true;
            thread.SetApartmentState(ApartmentState.STA);
            thread.Start();
            game.WaitForExit();
            thread.Join();
            if (failure != null)
                throw new InvalidOperationException("The in-game settings panel could not start.", failure);
        }

        private SessionMenu(Process game, string configPath, string sessionJson, bool allow60,
            string upscaleControl, string translationsPath)
        {
            this.game = game;
            this.configPath = configPath;
            this.upscaleControl = upscaleControl;
            phrases = ReadPhrases(translationsPath);
            var session = json.Deserialize<Dictionary<string, object>>(sessionJson);

            Text = "Majin Recompile - " + Phrase("Settings");
            FormBorderStyle = FormBorderStyle.FixedSingle;
            ClientSize = new Size(540, 407);
            StartPosition = FormStartPosition.Manual;
            AutoScaleMode = AutoScaleMode.Dpi;
            ShowInTaskbar = false;
            MinimizeBox = false;
            MaximizeBox = false;
            KeyPreview = true;
            BackColor = Background;
            ForeColor = Foreground;
            Font = new Font("Segoe UI", 10);

            var title = Caption("Majin Recompile", 22, 13, 480, 31);
            title.Font = new Font(Font.FontFamily, 17, FontStyle.Bold);
            title.ForeColor = Accent;
            Controls.Add(title);
            Controls.Add(Caption(Phrase("In-game settings") + "  |  " +
                Phrase(Value(session, "DiscEdition") == "USA" ? "North America" : "Europe"), 24, 47, 475, 23));

            var tabs = new TabControl {
                Bounds = new Rectangle(20, 80, 500, 250),
                DrawMode = TabDrawMode.OwnerDrawFixed,
                SizeMode = TabSizeMode.Fixed,
                ItemSize = new Size(140, 30)
            };
            tabs.DrawItem += DrawTab;
            var graphics = AddTab(tabs, Phrase("Graphics"));
            var upscaleTab = AddTab(tabs, Phrase("Upscaling"));
            var controls = AddTab(tabs, Phrase("Controls"));
            Controls.Add(tabs);

            output = AddChoice(graphics, "Window size", 15,
                WindowSizes, Array.IndexOf(WindowSizes, Value(session, "WindowSize")));
            scale = AddChoice(graphics, "Render scale", 47, new[] { "1x - Native (720p)", "2x - 1440p", "3x - 4K" },
                (int)session["RenderScale"] - 1);
            antiAliasing = AddChoice(graphics, "Anti-aliasing", 79,
                new[] { "Original", "FXAA" }, Value(session, "PostEffect") == "fxaa" ? 1 : 0);
            rendering = AddChoice(graphics, "Rendering path", 111,
                new[] { "Default", "ROV Compatibility", "RTV Compatibility (test)" },
                Array.IndexOf(RenderingKeys, Value(session, "RenderingPath")));
            speed = AddChoice(graphics, "Frame rate", 143,
                allow60 ? new[] { "Original", "60 FPS (test)" } : new[] { "Original" },
                Value(session, "FrameRateMode") == "60" ? 1 : 0);
            speed.Enabled = allow60;
            fullscreen = AddCheck(graphics, Phrase("Fullscreen"), 18, 181, (bool)session["Fullscreen"]);
            vsync = AddCheck(graphics, Phrase("VSync"), 180, 181, (bool)session["VSync"]);

            int initialMode = session.ContainsKey("Upscaler") ? Array.IndexOf(UpscaleKeys, Value(session, "Upscaler")) : 0;
            upscaling = AddChoice(upscaleTab, "Mode", 18, UpscaleCaptions, initialMode);
            applyUpscaling = ActionButton(Phrase("Apply now"), 203, 65, 160);
            applyUpscaling.Click += delegate { RequestUpscaling(); };
            upscaleTab.Controls.Add(applyUpscaling);
            var liveAvailable = !string.IsNullOrEmpty(upscaleControl);
            applyUpscaling.Enabled = upscaling.Enabled = liveAvailable;
            upscaleStatus = Caption(Phrase(liveAvailable ? "Applies in the current game session."
                : "Live switching requires a compatible build in RTV at 720p internal and 1080p or 1440p output."),
                18, 104, 435, 64);
            upscaleTab.Controls.Add(upscaleStatus);

            input = AddChoice(controls, "Input mode", 15,
                new[] { "Controller", "Keyboard and mouse" },
                Value(session, "InputMode") == "KeyboardMouse" ? 1 : 0);
            controls.Controls.Add(Caption(Phrase("Mouse sensitivity"), 18, 55, 175, 29));
            sensitivity = new NumericUpDown {
                Bounds = new Rectangle(203, 55, 115, 28),
                Minimum = 0.01m, Maximum = 10m, DecimalPlaces = 2, Increment = 0.05m,
                Value = Convert.ToDecimal(session["MouseSensitivity"]),
                BackColor = Background, ForeColor = Foreground
            };
            controls.Controls.Add(sensitivity);
            input.SelectedIndexChanged += delegate { sensitivity.Enabled = input.SelectedIndex == 1; };
            sensitivity.Enabled = input.SelectedIndex == 1;
            controls.Controls.Add(Caption(Phrase("WASD  Move\nShift  Run     E  Interact\nEnter  Pause     Tab  Map"), 18, 103, 445, 93));

            status = Caption(Phrase("Changes apply the next time you press Play."), 21, 333, 495, 23);
            Controls.Add(status);
            var save = ActionButton(Phrase("Save for next launch"), 20, 364, 225);
            save.Click += delegate { Save(); };
            Controls.Add(save);
            var resume = ActionButton(Phrase("Close (F11)"), 369, 364, 151);
            resume.Click += delegate { HideAndReturn(); };
            Controls.Add(resume);
            tabs.SelectedIndexChanged += delegate {
                status.Visible = save.Visible = tabs.SelectedTab != upscaleTab;
            };
            KeyDown += delegate(object sender, KeyEventArgs keys)
            {
                if (keys.KeyCode == Keys.Escape)
                {
                    keys.SuppressKeyPress = true;
                    HideAndReturn();
                }
            };
            FormClosing += delegate(object sender, FormClosingEventArgs args)
            {
                if (args.CloseReason != CloseReason.UserClosing)
                    return;
                args.Cancel = true;
                HideAndReturn();
            };

            // Keep a window handle for focus checks while the panel is hidden.
            var handle = Handle;
            monitor = new System.Windows.Forms.Timer { Interval = 16 };
            monitor.Tick += MonitorGame;
            monitor.Start();
        }

        private void MonitorGame(object sender, EventArgs args)
        {
            if (game.HasExited)
            {
                monitor.Stop();
                Application.ExitThread();
                return;
            }
            PollUpscaling();
            IntPtr foreground = GetForegroundWindow();
            uint focusedProcess;
            GetWindowThreadProcessId(foreground, out focusedProcess);
            bool isGame = focusedProcess == game.Id;
            if (isGame)
                gameWindow = foreground;
            bool isMenu = Visible && foreground == Handle;
            if (Visible && !isMenu && !isGame &&
                !output.DroppedDown && !scale.DroppedDown && !antiAliasing.DroppedDown &&
                !rendering.DroppedDown && !speed.DroppedDown && !input.DroppedDown && !upscaling.DroppedDown)
                Hide();
            if (!(isGame || isMenu))
            {
                monitoringKey = false;
                return;
            }
            // F11 is unused by either game build. Read only this key and only
            // while this session or its panel is focused.
            short state = GetAsyncKeyState((int)Keys.F11);
            bool down = state < 0;
            bool pressed = monitoringKey && !keyWasDown && (down || (state & 1) != 0);
            monitoringKey = true;
            keyWasDown = down;
            if (pressed)
            {
                if (Visible)
                    HideAndReturn();
                else
                    OpenOverGame();
            }
        }

        private void OpenOverGame()
        {
            var work = Screen.FromHandle(gameWindow).WorkingArea;
            WindowRect bounds;
            if (!GetWindowRect(gameWindow, out bounds))
                return;
            int left = bounds.Left + (bounds.Right - bounds.Left - Width) / 2;
            int top = bounds.Top + (bounds.Bottom - bounds.Top - Height) / 2;
            Location = new Point(
                Math.Max(work.Left, Math.Min(left, work.Right - Width)),
                Math.Max(work.Top, Math.Min(top, work.Bottom - Height)));
            Show(new GameOwner(gameWindow));
            Activate();
            Console.WriteLine("[Majin overlay] Opened.");
        }

        private void HideAndReturn()
        {
            Hide();
            Console.WriteLine("[Majin overlay] Closed.");
            if (gameWindow != IntPtr.Zero)
                SetForegroundWindow(gameWindow);
        }

        protected override void Dispose(bool disposing)
        {
            if (disposing && monitor != null)
                monitor.Dispose();
            base.Dispose(disposing);
        }

        private Dictionary<string, object> ReadPhrases(string translationsPath)
        {
            try
            {
                var path = Path.Combine(Path.GetDirectoryName(configPath), "launcher-language.json");
                if (!File.Exists(path))
                    return null;
                var locale = json.Deserialize<string>(File.ReadAllText(path));
                if (string.IsNullOrEmpty(locale) || locale == "en" || locale == "displayNames")
                    return null;
                var catalog = json.Deserialize<Dictionary<string, object>>(File.ReadAllText(translationsPath));
                object entries;
                return catalog != null && catalog.TryGetValue(locale, out entries)
                    ? entries as Dictionary<string, object> : null;
            }
            catch (IOException) { return null; }
            catch (UnauthorizedAccessException) { return null; }
            catch (ArgumentException) { return null; }
            catch (InvalidOperationException) { return null; }
        }

        private string Phrase(string english)
        {
            object translation;
            if (phrases != null && phrases.TryGetValue(english, out translation) && translation is string)
                return (string)translation;
            return english;
        }

        private void RequestUpscaling()
        {
            if (string.IsNullOrEmpty(upscaleControl) || upscaleDeadline != DateTime.MinValue ||
                upscaling.SelectedIndex < 0)
                return;
            try
            {
                var request = (++requestNumber).ToString(CultureInfo.InvariantCulture) + " " +
                    UpscaleKeys[upscaling.SelectedIndex];
                WriteAtomically(upscaleControl, request, Encoding.ASCII);
                upscaleDeadline = DateTime.UtcNow.AddSeconds(15);
                applyUpscaling.Enabled = upscaling.Enabled = false;
                upscaleStatus.ForeColor = Foreground;
                upscaleStatus.Text = Phrase("Waiting for the renderer...");
            }
            catch (IOException) { ShowUpscalingError(); }
            catch (UnauthorizedAccessException) { ShowUpscalingError(); }
        }

        private void PollUpscaling()
        {
            if (upscaleDeadline == DateTime.MinValue || DateTime.UtcNow < nextUpscalePoll)
                return;
            nextUpscalePoll = DateTime.UtcNow.AddMilliseconds(100);
            try
            {
                var path = upscaleControl + ".status";
                if (File.Exists(path))
                {
                    string[] fields;
                    using (var file = new FileStream(path, FileMode.Open, FileAccess.Read,
                        FileShare.ReadWrite | FileShare.Delete))
                    {
                        if (file.Length > 48)
                            throw new InvalidDataException();
                        using (var reader = new StreamReader(file, Encoding.ASCII))
                            fields = reader.ReadToEnd().Split(' ');
                    }
                    long id;
                    if (fields.Length == 3 && long.TryParse(fields[0], NumberStyles.None,
                        CultureInfo.InvariantCulture, out id) && id == requestNumber)
                    {
                        var activeMode = Array.IndexOf(UpscaleKeys, fields[1]);
                        if (activeMode >= 0)
                            upscaling.SelectedIndex = activeMode;
                        if (fields[2] == "applied" && activeMode >= 0)
                        {
                            upscaleStatus.Text = string.Format(Phrase("Applied: {0}"), Phrase(UpscaleCaptions[activeMode]));
                            upscaleStatus.ForeColor = Accent;
                            FinishUpscaleRequest();
                        }
                        else
                            ShowUpscalingError();
                        return;
                    }
                }
            }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
            if (DateTime.UtcNow >= upscaleDeadline)
                ShowUpscalingError();
        }

        private void FinishUpscaleRequest()
        {
            upscaleDeadline = DateTime.MinValue;
            applyUpscaling.Enabled = upscaling.Enabled = true;
        }

        private void ShowUpscalingError()
        {
            upscaleStatus.ForeColor = Color.LightSalmon;
            upscaleStatus.Text = Phrase("Switch not confirmed. You can try again.");
            FinishUpscaleRequest();
        }

        private static void WriteAtomically(string path, string contents, Encoding encoding)
        {
            string temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
            try
            {
                File.WriteAllText(temporary, contents, encoding);
                if (File.Exists(path))
                    File.Replace(temporary, path, null);
                else
                    File.Move(temporary, path);
            }
            finally
            {
                if (File.Exists(temporary))
                {
                    try { File.Delete(temporary); }
                    catch (IOException) { }
                    catch (UnauthorizedAccessException) { }
                }
            }
        }

        private void Save()
        {
            try
            {
                Directory.CreateDirectory(Path.GetDirectoryName(configPath));
                var preferences = File.Exists(configPath)
                    ? json.Deserialize<Dictionary<string, object>>(File.ReadAllText(configPath))
                    : new Dictionary<string, object>();
                if (preferences == null)
                    throw new InvalidDataException();
                preferences["WindowSize"] = WindowSizes[output.SelectedIndex];
                preferences["RenderScale"] = scale.SelectedIndex + 1;
                preferences["PostEffect"] = antiAliasing.SelectedIndex == 1 ? "fxaa" : "none";
                preferences["RenderingPath"] = RenderingKeys[rendering.SelectedIndex];
                preferences["FrameRateMode"] = speed.SelectedIndex == 1 ? "60" : "Original";
                preferences["Fullscreen"] = fullscreen.Checked;
                preferences["VSync"] = vsync.Checked;
                preferences["InputMode"] = input.SelectedIndex == 1 ? "KeyboardMouse" : "Controller";
                preferences["MouseSensitivity"] = sensitivity.Value;
                WriteAtomically(configPath, json.Serialize(preferences), new UTF8Encoding(false));
                status.ForeColor = Accent;
                status.Text = Phrase("Saved. Changes apply on the next launch.");
            }
            catch (Exception error)
            {
                if (!(error is IOException || error is UnauthorizedAccessException ||
                      error is ArgumentException || error is InvalidOperationException))
                    throw;
                status.ForeColor = Color.LightSalmon;
                status.Text = Phrase("Settings could not be saved.");
            }
        }

        private static string Value(Dictionary<string, object> fields, string key)
        {
            return Convert.ToString(fields[key], System.Globalization.CultureInfo.InvariantCulture);
        }

        private static Label Caption(string text, int x, int y, int w, int h)
        {
            return new Label {
                Text = text, Bounds = new Rectangle(x, y, w, h),
                TextAlign = ContentAlignment.MiddleLeft, ForeColor = Foreground
            };
        }

        private static TabPage AddTab(TabControl tabs, string title)
        {
            var tab = new TabPage(title) { BackColor = Surface, ForeColor = Foreground };
            tabs.TabPages.Add(tab);
            return tab;
        }

        private static void DrawTab(object sender, DrawItemEventArgs draw)
        {
            var tabs = (TabControl)sender;
            bool active = draw.Index == tabs.SelectedIndex;
            using (var fill = new SolidBrush(active ? Accent : Surface))
                draw.Graphics.FillRectangle(fill, draw.Bounds);
            TextRenderer.DrawText(draw.Graphics, tabs.TabPages[draw.Index].Text, tabs.Font, draw.Bounds,
                active ? Background : Foreground,
                TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter);
        }

        private ComboBox AddChoice(Control parent, string label, int y, string[] choices, int selected)
        {
            parent.Controls.Add(Caption(Phrase(label), 18, y, 175, 28));
            var choice = new ComboBox {
                Bounds = new Rectangle(203, y, 251, 28), DropDownStyle = ComboBoxStyle.DropDownList,
                BackColor = Background, ForeColor = Foreground, FlatStyle = FlatStyle.Flat
            };
            choice.Items.AddRange(Array.ConvertAll(choices, Phrase));
            choice.SelectedIndex = selected >= 0 && selected < choices.Length ? selected : 0;
            parent.Controls.Add(choice);
            return choice;
        }

        private static CheckBox AddCheck(Control parent, string text, int x, int y, bool enabled)
        {
            var check = new CheckBox {
                Text = text, Bounds = new Rectangle(x, y, 140, 26), Checked = enabled,
                ForeColor = Foreground
            };
            parent.Controls.Add(check);
            return check;
        }

        private static Button ActionButton(string text, int x, int y, int width)
        {
            return new Button {
                Text = text, Bounds = new Rectangle(x, y, width, 31), FlatStyle = FlatStyle.Flat,
                BackColor = Surface, ForeColor = Foreground
            };
        }
    }
}
