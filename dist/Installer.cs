using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Text;
using System.Text.RegularExpressions;
using System.Windows.Forms;
using Microsoft.Win32;

[assembly: AssemblyTitle("Abyss Multiplayer Installer")]
[assembly: AssemblyDescription("Unofficial installer for the Abyss Multiplayer mod")]
[assembly: AssemblyCompany("Abyss Multiplayer")]
[assembly: AssemblyProduct("Abyss Multiplayer")]
[assembly: AssemblyCopyright("Copyright (c) Abyss Multiplayer")]
[assembly: AssemblyVersion("1.0.0.1")]
[assembly: AssemblyFileVersion("1.0.0.1")]

namespace AbyssMultiplayerInstaller {
    static class Program {
        [STAThread]
        static void Main() {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            Application.Run(new MainForm());
        }
    }

    class MainForm : Form {
        const string GameExeName = "MadeInAbyss-Win64-Shipping.exe";

        static readonly HashSet<string> BuiltInUe4ssMods = new HashSet<string>(StringComparer.OrdinalIgnoreCase) {
            "ActorDumperMod",
            "BPML_GenericFunctions",
            "BPModLoaderMod",
            "CheatManagerEnablerMod",
            "ConsoleCommandsMod",
            "ConsoleEnablerMod",
            "EventViewerMod",
            "jsbLuaProfilerMod",
            "Keybinds",
            "KismetDebuggerMod",
            "LineTraceMod",
            "shared",
            "SplitScreenMod"
        };

        TextBox pathBox;
        Label statusLabel;
        Button browseBtn;
        Button installBtn;
        Button uninstallBtn;

        public MainForm() {
            Text = "Abyss Multiplayer Installer";
            ClientSize = new Size(580, 305);
            FormBorderStyle = FormBorderStyle.FixedDialog;
            MaximizeBox = false;
            StartPosition = FormStartPosition.CenterScreen;
            Font = new Font("Segoe UI", 9.5f);

            var title = new Label {
                Text = "Made in Abyss: Binary Star Falling into Darkness — Multiplayer Mod",
                Font = new Font("Segoe UI", 11f, FontStyle.Bold),
                Location = new Point(20, 16),
                Size = new Size(540, 26)
            };
            var desc = new Label {
                Text = "Select your game's Win64 folder (containing MadeInAbyss-Win64-Shipping.exe).\nRE-UE4SS v4.0.0 is bundled and will be installed or upgraded automatically.",
                Location = new Point(20, 48),
                Size = new Size(540, 40),
                ForeColor = Color.FromArgb(60, 60, 60)
            };

            List<string> detected = DiscoverGameWin64Folders();
            string initialPath = detected.Count > 0 ? detected[0] : "";

            pathBox = new TextBox {
                Location = new Point(20, 98),
                Size = new Size(445, 26),
                Text = initialPath
            };
            browseBtn = new Button {
                Text = "Browse...",
                Location = new Point(475, 96),
                Size = new Size(85, 28)
            };
            browseBtn.Click += (s, e) => BrowseFolder();

            installBtn = new Button {
                Text = "Install / Update Mod",
                Location = new Point(20, 142),
                Size = new Size(265, 36),
                Font = new Font("Segoe UI", 10f, FontStyle.Bold),
                BackColor = Color.FromArgb(34, 139, 34),
                ForeColor = Color.White,
                FlatStyle = FlatStyle.Flat
            };
            installBtn.Click += (s, e) => DoInstall();

            uninstallBtn = new Button {
                Text = "Uninstall Mod",
                Location = new Point(295, 142),
                Size = new Size(265, 36),
                Font = new Font("Segoe UI", 9.5f)
            };
            uninstallBtn.Click += (s, e) => DoUninstall();

            string initialStatus;
            Color initialColor;
            if (detected.Count == 1) {
                initialStatus = "Auto-detected game Win64 folder! Click Install / Update Mod to proceed.";
                initialColor = Color.DarkGreen;
            } else if (detected.Count > 1) {
                initialStatus = "Auto-detected " + detected.Count + " game installs (pre-filled first). Verify or click Browse..., then Install.";
                initialColor = Color.DarkBlue;
            } else {
                initialStatus = "Could not auto-detect MadeInAbyss-Win64-Shipping.exe.\nClick Browse... to select your game folder or Win64 folder.";
                initialColor = Color.DarkBlue;
            }

            statusLabel = new Label {
                Text = initialStatus,
                Location = new Point(20, 190),
                Size = new Size(540, 100),
                ForeColor = initialColor
            };

            Controls.AddRange(new Control[] { title, desc, pathBox, browseBtn, installBtn, uninstallBtn, statusLabel });
        }

        static List<string> DiscoverGameWin64Folders() {
            var results = new List<string>();
            var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

            // 1. Steam registry + libraryfolders.vdf
            foreach (string steamRoot in GetSteamRoots()) {
                CheckSteamLibrary(steamRoot, results, seen);
                string[] vdfCandidates = {
                    Path.Combine(steamRoot, "steamapps", "libraryfolders.vdf"),
                    Path.Combine(steamRoot, "config", "libraryfolders.vdf")
                };
                foreach (string vdf in vdfCandidates) {
                    if (!File.Exists(vdf)) continue;
                    try {
                        string content = File.ReadAllText(vdf);
                        foreach (Match m in Regex.Matches(content, "\"path\"\\s+\"([^\"]+)\"", RegexOptions.IgnoreCase)) {
                            string libPath = m.Groups[1].Value.Replace("\\\\", "\\");
                            CheckSteamLibrary(libPath, results, seen);
                        }
                    } catch { }
                }
            }

            // 2. Windows Uninstall registry entries (Steam App 1324340 or custom installers)
            CheckUninstallRegistry(RegistryHive.LocalMachine, RegistryView.Registry64, results, seen);
            CheckUninstallRegistry(RegistryHive.LocalMachine, RegistryView.Registry32, results, seen);
            CheckUninstallRegistry(RegistryHive.CurrentUser, RegistryView.Default, results, seen);

            // 3. User profile locations (Downloads, Games, Desktop, Documents)
            string userProfile = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
            string[] userFolders = {
                Path.Combine(userProfile, "Downloads"),
                Path.Combine(userProfile, "Games"),
                Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory),
                Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments)
            };
            foreach (string folder in userFolders) {
                SearchDirectoryBounded(folder, 4, results, seen);
            }

            // 4. Common locations across all ready drives
            try {
                foreach (DriveInfo drive in DriveInfo.GetDrives()) {
                    if (!drive.IsReady) continue;
                    if (drive.DriveType != DriveType.Fixed && drive.DriveType != DriveType.Removable) continue;
                    string root = drive.RootDirectory.FullName;

                    CheckSteamLibrary(Path.Combine(root, "Steam"), results, seen);
                    CheckSteamLibrary(Path.Combine(root, "SteamLibrary"), results, seen);
                    CheckSteamLibrary(Path.Combine(root, "Program Files (x86)", "Steam"), results, seen);
                    CheckSteamLibrary(Path.Combine(root, "Program Files", "Steam"), results, seen);

                    SearchDirectoryBounded(Path.Combine(root, "Games"), 4, results, seen);
                    SearchDirectoryBounded(Path.Combine(root, "Game"), 4, results, seen);

                    ScanNamedSubdirs(Path.Combine(root, "Program Files (x86)"), 3, results, seen);
                    ScanNamedSubdirs(Path.Combine(root, "Program Files"), 3, results, seen);
                    ScanNamedSubdirs(root, 4, results, seen);
                }
            } catch { }

            return results;
        }

        static IEnumerable<string> GetSteamRoots() {
            var roots = new List<string>();
            var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            string[] regPaths = {
                @"HKEY_LOCAL_MACHINE\SOFTWARE\WOW6432Node\Valve\Steam|InstallPath",
                @"HKEY_LOCAL_MACHINE\SOFTWARE\Valve\Steam|InstallPath",
                @"HKEY_CURRENT_USER\Software\Valve\Steam|SteamPath"
            };
            foreach (string entry in regPaths) {
                string[] parts = entry.Split('|');
                try {
                    object val = Registry.GetValue(parts[0], parts[1], null);
                    if (val is string) {
                        string p = ((string)val).Replace('/', '\\').Trim();
                        if (Directory.Exists(p) && seen.Add(p)) roots.Add(p);
                    }
                } catch { }
            }
            return roots;
        }

        static void CheckSteamLibrary(string libraryRoot, List<string> results, HashSet<string> seen) {
            if (string.IsNullOrEmpty(libraryRoot) || !Directory.Exists(libraryRoot)) return;
            string common = Path.Combine(libraryRoot, "steamapps", "common");
            if (!Directory.Exists(common)) return;
            TryAddWin64(Path.Combine(common, "Made in Abyss Binary Star Falling into Darkness"), results, seen);
            try {
                foreach (string dir in Directory.GetDirectories(common)) {
                    string name = Path.GetFileName(dir);
                    if (name.IndexOf("Abyss", StringComparison.OrdinalIgnoreCase) >= 0) {
                        TryAddWin64(dir, results, seen);
                    }
                }
            } catch { }
        }

        static void CheckUninstallRegistry(RegistryHive hive, RegistryView view, List<string> results, HashSet<string> seen) {
            try {
                using (RegistryKey baseKey = RegistryKey.OpenBaseKey(hive, view))
                using (RegistryKey uninstall = baseKey.OpenSubKey(@"SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall")) {
                    if (uninstall == null) return;
                    foreach (string subName in uninstall.GetSubKeyNames()) {
                        try {
                            using (RegistryKey sub = uninstall.OpenSubKey(subName)) {
                                if (sub == null) continue;
                                string displayName = sub.GetValue("DisplayName") as string ?? "";
                                bool isMatch = string.Equals(subName, "Steam App 1324340", StringComparison.OrdinalIgnoreCase)
                                    || displayName.IndexOf("Made in Abyss", StringComparison.OrdinalIgnoreCase) >= 0;
                                if (!isMatch) continue;
                                string loc = sub.GetValue("InstallLocation") as string;
                                if (!string.IsNullOrEmpty(loc)) TryAddWin64(loc, results, seen);
                            }
                        } catch { }
                    }
                }
            } catch { }
        }

        static void ScanNamedSubdirs(string parentDir, int maxDepth, List<string> results, HashSet<string> seen) {
            if (!Directory.Exists(parentDir)) return;
            try {
                foreach (string dir in Directory.GetDirectories(parentDir)) {
                    if (IsReparsePointOrSystemSkip(dir)) continue;
                    string name = Path.GetFileName(dir);
                    if (name.IndexOf("Abyss", StringComparison.OrdinalIgnoreCase) >= 0
                        || name.IndexOf("Binary Star", StringComparison.OrdinalIgnoreCase) >= 0
                        || name.IndexOf("MadeInAbyss", StringComparison.OrdinalIgnoreCase) >= 0) {
                        SearchDirectoryBounded(dir, maxDepth, results, seen);
                    } else if (name.IndexOf("Steam", StringComparison.OrdinalIgnoreCase) >= 0) {
                        CheckSteamLibrary(dir, results, seen);
                    }
                }
            } catch { }
        }

        static void SearchDirectoryBounded(string dir, int maxDepth, List<string> results, HashSet<string> seen) {
            if (string.IsNullOrEmpty(dir) || !Directory.Exists(dir)) return;
            if (IsReparsePointOrSystemSkip(dir)) return;

            if (TryAddWin64(dir, results, seen)) {
                return;
            }
            if (maxDepth <= 0) return;

            try {
                foreach (string sub in Directory.GetDirectories(dir)) {
                    SearchDirectoryBounded(sub, maxDepth - 1, results, seen);
                }
            } catch { }
        }

        static bool IsReparsePointOrSystemSkip(string dir) {
            string name = Path.GetFileName(dir);
            if (string.Equals(name, "$Recycle.Bin", StringComparison.OrdinalIgnoreCase)
                || string.Equals(name, "System Volume Information", StringComparison.OrdinalIgnoreCase)
                || string.Equals(name, "Windows", StringComparison.OrdinalIgnoreCase)
                || string.Equals(name, "node_modules", StringComparison.OrdinalIgnoreCase)
                || string.Equals(name, ".git", StringComparison.OrdinalIgnoreCase)
                || string.Equals(name, "$WinREAgent", StringComparison.OrdinalIgnoreCase)) {
                return true;
            }
            try {
                FileAttributes attrs = File.GetAttributes(dir);
                if ((attrs & FileAttributes.ReparsePoint) != 0) return true;
            } catch {
                return true;
            }
            return false;
        }

        static string ResolveWin64(string candidate) {
            if (string.IsNullOrEmpty(candidate) || !Directory.Exists(candidate)) return null;
            string[] probes = {
                candidate,
                Path.Combine(candidate, "Win64"),
                Path.Combine(candidate, "Binaries", "Win64"),
                Path.Combine(candidate, "MadeInAbyss", "Binaries", "Win64"),
                Path.Combine(candidate, "MadeInAbyss-BSFD", "Binaries", "Win64")
            };
            foreach (string probe in probes) {
                try {
                    if (File.Exists(Path.Combine(probe, GameExeName))) {
                        return Path.GetFullPath(probe).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
                    }
                } catch { }
            }
            return null;
        }

        static bool TryAddWin64(string candidate, List<string> results, HashSet<string> seen) {
            string resolved = ResolveWin64(candidate);
            if (resolved == null) return false;
            if (seen.Add(resolved)) results.Add(resolved);
            return true;
        }

        void BrowseFolder() {
            using (var dlg = new FolderBrowserDialog()) {
                dlg.Description = "Select your game folder or Win64 folder containing MadeInAbyss-Win64-Shipping.exe";
                if (Directory.Exists(pathBox.Text)) dlg.SelectedPath = pathBox.Text;
                if (dlg.ShowDialog() == DialogResult.OK) {
                    string p = dlg.SelectedPath;
                    string resolved = ResolveWin64(p);
                    if (resolved == null) {
                        var found = new List<string>();
                        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                        SearchDirectoryBounded(p, 3, found, seen);
                        if (found.Count > 0) resolved = found[0];
                    }
                    pathBox.Text = resolved ?? p;
                }
            }
        }

        static int GetUe4ssMajorVersion(string dllPath) {
            try {
                FileVersionInfo info = FileVersionInfo.GetVersionInfo(dllPath);
                return Math.Max(info.FileMajorPart, info.ProductMajorPart);
            } catch {
                return 0;
            }
        }

        static bool IsUe4ssProxyDll(string dllPath) {
            if (!File.Exists(dllPath)) return false;
            try {
                FileVersionInfo info = FileVersionInfo.GetVersionInfo(dllPath);
                string combined = (info.ProductName ?? "") + " " + (info.FileDescription ?? "") + " " + (info.InternalName ?? "");
                return combined.IndexOf("UE4SS", StringComparison.OrdinalIgnoreCase) >= 0
                    || combined.IndexOf("proxy.rc", StringComparison.OrdinalIgnoreCase) >= 0;
            } catch {
                return false;
            }
        }

        void SetUiBusy(bool busy) {
            browseBtn.Enabled = !busy;
            installBtn.Enabled = !busy;
            uninstallBtn.Enabled = !busy;
            pathBox.Enabled = !busy;
            Cursor = busy ? Cursors.WaitCursor : Cursors.Default;
        }

        void DoInstall() {
            string win64 = pathBox.Text.Trim();
            string resolved = ResolveWin64(win64);
            if (resolved != null && !string.Equals(resolved, win64, StringComparison.OrdinalIgnoreCase)) {
                win64 = resolved;
                pathBox.Text = resolved;
            }

            if (!Directory.Exists(win64) || !File.Exists(Path.Combine(win64, GameExeName))) {
                statusLabel.ForeColor = Color.Firebrick;
                statusLabel.Text = "Error: MadeInAbyss-Win64-Shipping.exe not found in that folder.\nPlease select the game folder or Win64 folder.";
                return;
            }

            try {
                if (Process.GetProcessesByName("MadeInAbyss-Win64-Shipping").Length > 0) {
                    statusLabel.ForeColor = Color.Firebrick;
                    statusLabel.Text = "Made in Abyss is currently running. Please close the game first, then click Install.";
                    return;
                }
            } catch { }

            SetUiBusy(true);
            statusLabel.ForeColor = Color.DarkBlue;
            statusLabel.Text = "Installing RE-UE4SS v4 and AbyssMultiplayer, please wait...";
            Application.DoEvents();

            string tempDir = Path.Combine(Path.GetTempPath(), "AMP_" + Guid.NewGuid().ToString("N").Substring(0, 8));
            try {
                Directory.CreateDirectory(tempDir);
                string tempZip = Path.Combine(tempDir, "payload.zip");

                using (var res = Assembly.GetExecutingAssembly().GetManifestResourceStream("payload.zip")) {
                    if (res == null) throw new InvalidOperationException("Embedded payload.zip resource is missing.");
                    using (var fs = File.Create(tempZip)) {
                        res.CopyTo(fs);
                    }
                }
                ZipFile.ExtractToDirectory(tempZip, tempDir);

                string ue4ssRoot = Path.Combine(win64, "ue4ss");
                string targetModsDir = Path.Combine(ue4ssRoot, "Mods");
                string legacyModsDir = Path.Combine(win64, "Mods");
                string modTarget = Path.Combine(targetModsDir, "AbyssMultiplayer");

                // Preserve existing AbyssMultiplayer network_config.ini if user already customized it
                string existingNetCfg = null;
                string[] netCfgCandidates = {
                    Path.Combine(modTarget, "network_config.ini"),
                    Path.Combine(legacyModsDir, "AbyssMultiplayer", "network_config.ini")
                };
                foreach (string cfg in netCfgCandidates) {
                    if (File.Exists(cfg)) {
                        existingNetCfg = File.ReadAllText(cfg, Encoding.UTF8);
                        break;
                    }
                }

                // Preserve credentials from an older install in the per-user backup, never in the LAN package.
                string existingEosCfg = null;
                string[] eosCfgCandidates = {
                    Path.Combine(modTarget, "eos_config.ini"),
                    Path.Combine(legacyModsDir, "AbyssMultiplayer", "eos_config.ini")
                };
                foreach (string cfg in eosCfgCandidates) {
                    if (!File.Exists(cfg)) continue;
                    string candidateEosCfg = File.ReadAllText(cfg, Encoding.UTF8);
                    if (existingEosCfg == null ||
                        GetConfiguredEosKeys(candidateEosCfg).Count > GetConfiguredEosKeys(existingEosCfg).Count) {
                        existingEosCfg = candidateEosCfg;
                    }
                    if (HasCompleteEosConfig(candidateEosCfg)) {
                        existingEosCfg = candidateEosCfg;
                        break;
                    }
                }
                if (HasAnyEosConfigValue(existingEosCfg)) {
                    SaveEosConfigBackup(existingEosCfg);
                }

                // Read any existing mods.txt before upgrading/migrating
                string[] previousSubModsTxt = null;
                string subModsTxtPath = Path.Combine(targetModsDir, "mods.txt");
                if (File.Exists(subModsTxtPath)) {
                    previousSubModsTxt = File.ReadAllLines(subModsTxtPath);
                }

                string[] legacyModsTxt = null;
                string legacyModsTxtPath = Path.Combine(legacyModsDir, "mods.txt");
                if (File.Exists(legacyModsTxtPath)) {
                    legacyModsTxt = File.ReadAllLines(legacyModsTxtPath);
                }

                // Detect existing UE4SS state
                bool hasRootUe4ss = File.Exists(Path.Combine(win64, "UE4SS.dll"));
                string subUe4ssDll = Path.Combine(ue4ssRoot, "UE4SS.dll");
                bool hasSubUe4ss = File.Exists(subUe4ssDll);
                int subVersion = hasSubUe4ss ? GetUe4ssMajorVersion(subUe4ssDll) : -1;
                bool needsUe4ssInstallOrUpgrade = !hasSubUe4ss || subVersion < 4;

                string ue4ssSummary;
                if (!hasSubUe4ss && !hasRootUe4ss) {
                    ue4ssSummary = "Installed RE-UE4SS v4.0.0";
                } else if (hasRootUe4ss || (hasSubUe4ss && subVersion < 4)) {
                    ue4ssSummary = "Upgraded RE-UE4SS to v4.0.0";
                } else {
                    ue4ssSummary = "RE-UE4SS v4 verified";
                }

                // Remove old UE4SS proxy DLLs like xinput1_3.dll to prevent double injection
                string xinputProxy = Path.Combine(win64, "xinput1_3.dll");
                if (IsUe4ssProxyDll(xinputProxy)) {
                    File.Delete(xinputProxy);
                }

                // Clean legacy root-level UE4SS files if an older version was installed directly in Win64
                if (hasRootUe4ss) {
                    CleanupLegacyRootUe4ss(win64);
                }

                // Install / upgrade RE-UE4SS v4 files
                string bundleRoot = Path.Combine(tempDir, "ue4ss_bundle");
                string bundleDwmapi = Path.Combine(bundleRoot, "dwmapi.dll");
                string bundleUe4ss = Path.Combine(bundleRoot, "ue4ss");

                File.Copy(bundleDwmapi, Path.Combine(win64, "dwmapi.dll"), true);

                if (needsUe4ssInstallOrUpgrade) {
                    Directory.CreateDirectory(ue4ssRoot);
                    string oldSettings = Path.Combine(ue4ssRoot, "UE4SS-settings.ini");
                    if (File.Exists(oldSettings)) {
                        File.Copy(oldSettings, oldSettings + ".bak", true);
                    }
                    string oldCache = Path.Combine(ue4ssRoot, "cache");
                    if (Directory.Exists(oldCache)) {
                        Directory.Delete(oldCache, true);
                    }
                    CopyDirectory(bundleUe4ss, ue4ssRoot);
                } else {
                    Directory.CreateDirectory(targetModsDir);
                    string settingsPath = Path.Combine(ue4ssRoot, "UE4SS-settings.ini");
                    if (!File.Exists(settingsPath)) {
                        File.Copy(Path.Combine(bundleUe4ss, "UE4SS-settings.ini"), settingsPath, true);
                    }
                }

                // Migrate any existing mods from Win64\Mods\ into Win64\ue4ss\Mods\
                List<string> migratedMods = MigrateLegacyMods(legacyModsDir, targetModsDir);

                // Install AbyssMultiplayer into Win64\ue4ss\Mods\AbyssMultiplayer
                if (Directory.Exists(modTarget)) Directory.Delete(modTarget, true);
                CopyDirectory(Path.Combine(tempDir, "AbyssMultiplayer"), modTarget);
                if (!string.IsNullOrEmpty(existingNetCfg)) {
                    File.WriteAllText(Path.Combine(modTarget, "network_config.ini"), existingNetCfg, new UTF8Encoding(false));
                }
                RemoveObsoleteEosFiles(modTarget);

                // Merge mods.txt entries and ensure AbyssMultiplayer : 1
                UpdateModsTxt(subModsTxtPath, previousSubModsTxt, legacyModsTxt);

                // Write BOM-free MemberVariableLayout.ini next to UE4SS.dll and ensure bUseUObjectArrayCache = false
                WriteMemberVariableLayoutIni(ue4ssRoot);
                string gameCfgDir = Path.Combine(ue4ssRoot, "MadeInAbyss");
                if (Directory.Exists(gameCfgDir)) {
                    WriteMemberVariableLayoutIni(gameCfgDir);
                }
                PatchUe4ssSettingsIni(Path.Combine(ue4ssRoot, "UE4SS-settings.ini"));

                var summary = new StringBuilder();
                summary.Append(ue4ssSummary);
                if (migratedMods.Count > 0) {
                    summary.Append(" & migrated ").Append(migratedMods.Count).Append(migratedMods.Count == 1 ? " mod" : " mods");
                    summary.Append(" (").Append(string.Join(", ", migratedMods.ToArray())).Append(")");
                }
                summary.Append(".\nInstalled AbyssMultiplayer into: ").Append(modTarget);
                summary.Append("\nLAN play requires no account or online-service setup.");
                summary.Append("\nLaunch the game and press Esc -> Multiplayer!");

                statusLabel.ForeColor = Color.DarkGreen;
                statusLabel.Text = summary.ToString();
            } catch (Exception ex) {
                statusLabel.ForeColor = Color.Firebrick;
                statusLabel.Text = "Install failed: " + ex.Message;
            } finally {
                try {
                    if (Directory.Exists(tempDir)) Directory.Delete(tempDir, true);
                } catch { }
                SetUiBusy(false);
            }
        }

        static void RemoveObsoleteEosFiles(string modTarget) {
            string[] obsoleteFiles = {
                Path.Combine(modTarget, "eos_config.ini"),
                Path.Combine(modTarget, "eos_config.ini.example"),
                Path.Combine(modTarget, "dlls", "EOSSDK-Win64-Shipping.dll")
            };
            foreach (string file in obsoleteFiles) {
                if (File.Exists(file)) File.Delete(file);
            }
        }

        static void CleanupLegacyRootUe4ss(string win64) {
            string[] legacyFiles = {
                "UE4SS.dll",
                "UE4SS.pdb",
                "UE4SS-settings.ini",
                "UE4SS.log",
                "MemberVariableLayout.ini",
                "Changelog.md",
                "LICENSE",
                "README.md"
            };
            foreach (string f in legacyFiles) {
                string p = Path.Combine(win64, f);
                if (File.Exists(p)) File.Delete(p);
            }

            string[] legacyDirs = {
                "UE4SS_Signatures",
                "VTableLayoutTemplates",
                "MemberVarLayoutTemplates",
                "Default_UVTD_Configs",
                "CustomGameConfigs",
                "UE4SS_SDK_Backends",
                "MapGenBP",
                "Docs",
                "cache"
            };
            foreach (string d in legacyDirs) {
                string p = Path.Combine(win64, d);
                if (Directory.Exists(p)) Directory.Delete(p, true);
            }
        }

        static List<string> MigrateLegacyMods(string legacyModsDir, string targetModsDir) {
            var migrated = new List<string>();
            if (!Directory.Exists(legacyModsDir)) return migrated;

            Directory.CreateDirectory(targetModsDir);

            foreach (string srcModDir in Directory.GetDirectories(legacyModsDir)) {
                string modName = Path.GetFileName(srcModDir);
                if (string.Equals(modName, "AbyssMultiplayer", StringComparison.OrdinalIgnoreCase)
                    || BuiltInUe4ssMods.Contains(modName)) {
                    Directory.Delete(srcModDir, true);
                    continue;
                }

                string dstModDir = Path.Combine(targetModsDir, modName);
                if (!Directory.Exists(dstModDir)) {
                    MoveDirectorySafe(srcModDir, dstModDir);
                    migrated.Add(modName);
                } else {
                    MergeDirectoryMissing(srcModDir, dstModDir);
                    migrated.Add(modName);
                }
            }

            string legacyModsTxt = Path.Combine(legacyModsDir, "mods.txt");
            if (File.Exists(legacyModsTxt)) {
                File.Delete(legacyModsTxt);
            }

            try {
                if (Directory.GetFiles(legacyModsDir).Length == 0 && Directory.GetDirectories(legacyModsDir).Length == 0) {
                    Directory.Delete(legacyModsDir, false);
                }
            } catch { }

            return migrated;
        }

        static void UpdateModsTxt(string targetModsTxtPath, string[] previousSubLines, string[] legacyLines) {
            var lines = File.Exists(targetModsTxtPath)
                ? new List<string>(File.ReadAllLines(targetModsTxtPath))
                : new List<string>();

            var existingKeys = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (string line in lines) {
                string name;
                string val;
                if (TryParseModsTxtLine(line, out name, out val)) {
                    existingKeys.Add(name);
                }
            }

            var toInsert = new List<string>();
            CollectCustomModsTxtEntries(previousSubLines, existingKeys, toInsert);
            CollectCustomModsTxtEntries(legacyLines, existingKeys, toInsert);

            // Ensure AbyssMultiplayer : 1 is enabled and in mods.txt
            bool updatedMp = false;
            for (int i = 0; i < lines.Count; i++) {
                string name;
                string val;
                if (TryParseModsTxtLine(lines[i], out name, out val)
                    && string.Equals(name, "AbyssMultiplayer", StringComparison.OrdinalIgnoreCase)) {
                    lines[i] = "AbyssMultiplayer : 1";
                    updatedMp = true;
                    break;
                }
            }
            if (!updatedMp) {
                toInsert.Insert(0, "AbyssMultiplayer : 1");
            }

            if (toInsert.Count > 0) {
                int insertAt = lines.Count;
                for (int i = 0; i < lines.Count; i++) {
                    string trimmed = lines[i].Trim();
                    if (trimmed.IndexOf("Built-in keybinds", StringComparison.OrdinalIgnoreCase) >= 0
                        || Regex.IsMatch(trimmed, @"^Keybinds\s*:", RegexOptions.IgnoreCase)) {
                        insertAt = i;
                        break;
                    }
                }
                lines.InsertRange(insertAt, toInsert);
            }

            File.WriteAllText(targetModsTxtPath, string.Join("\r\n", lines.ToArray()) + "\r\n", new UTF8Encoding(false));
        }

        static void CollectCustomModsTxtEntries(string[] sourceLines, HashSet<string> existingKeys, List<string> toInsert) {
            if (sourceLines == null) return;
            foreach (string line in sourceLines) {
                string name;
                string val;
                if (!TryParseModsTxtLine(line, out name, out val)) continue;
                if (BuiltInUe4ssMods.Contains(name)) continue;
                if (string.Equals(name, "AbyssMultiplayer", StringComparison.OrdinalIgnoreCase)) continue;
                if (existingKeys.Add(name)) {
                    toInsert.Add(name + " : " + val);
                }
            }
        }

        static bool TryParseModsTxtLine(string line, out string modName, out string enabledVal) {
            modName = null;
            enabledVal = null;
            if (string.IsNullOrEmpty(line) || line.IndexOf(';') >= 0) return false;
            Match m = Regex.Match(line, @"^\s*([^:\s]+)\s*:\s*([01])\s*$");
            if (!m.Success) return false;
            modName = m.Groups[1].Value;
            enabledVal = m.Groups[2].Value;
            return true;
        }

        static void WriteMemberVariableLayoutIni(string targetDir) {
            string content =
                "; Made in Abyss: Binary Star Falling into Darkness (UE 4.25)\r\n" +
                "; Verified with UE4SS 4.0.0. Place alongside the active UE4SS.dll.\r\n" +
                "[UClass]\r\n" +
                "ClassConfigName = 0x144\r\n" +
                "ClassDefaultObject = 0x178\r\n" +
                "Interfaces = 0x238\r\n";
            File.WriteAllText(Path.Combine(targetDir, "MemberVariableLayout.ini"), content, new UTF8Encoding(false));
        }

        static void PatchUe4ssSettingsIni(string settingsIniPath) {
            if (!File.Exists(settingsIniPath)) {
                throw new FileNotFoundException("The bundled UE4SS-settings.ini is missing.", settingsIniPath);
            }

            string ini = File.ReadAllText(settingsIniPath);
            ini = SetIniValue(ini, "General", "bUseUObjectArrayCache", "false");
            ini = SetIniValue(ini, "Debug", "ConsoleEnabled", "0");
            ini = SetIniValue(ini, "Debug", "GuiConsoleEnabled", "0");
            File.WriteAllText(settingsIniPath, ini, new UTF8Encoding(false));
        }

        static string SetIniValue(string ini, string section, string key, string value) {
            var lines = new List<string>(ini.Replace("\r\n", "\n").Replace('\r', '\n').Split('\n'));
            var sectionHeaders = new List<int>();
            string sectionHeader = "[" + section + "]";
            for (int i = 0; i < lines.Count; i++) {
                if (string.Equals(lines[i].Trim(), sectionHeader, StringComparison.OrdinalIgnoreCase)) {
                    sectionHeaders.Add(i);
                }
            }

            if (sectionHeaders.Count == 0) {
                while (lines.Count > 0 && lines[lines.Count - 1].Length == 0) lines.RemoveAt(lines.Count - 1);
                if (lines.Count > 0) lines.Add("");
                lines.Add(sectionHeader);
                lines.Add(key + " = " + value);
            } else {
                var assignment = new Regex(@"^\s*" + Regex.Escape(key) + @"\s*=", RegexOptions.IgnoreCase);
                for (int block = sectionHeaders.Count - 1; block >= 0; block--) {
                    int start = sectionHeaders[block];
                    int end = block + 1 < sectionHeaders.Count ? sectionHeaders[block + 1] : lines.Count;
                    for (int i = start + 1; i < end; i++) {
                        if (!lines[i].TrimStart().StartsWith("[", StringComparison.Ordinal)) continue;
                        end = i;
                        break;
                    }

                    int first = -1;
                    for (int i = start + 1; i < end; i++) {
                        if (!assignment.IsMatch(lines[i])) continue;
                        if (first < 0) {
                            first = i;
                            lines[i] = key + " = " + value;
                        } else {
                            lines.RemoveAt(i);
                            i--;
                            end--;
                        }
                    }
                    if (first < 0) lines.Insert(end, key + " = " + value);
                }
            }

            return string.Join("\r\n", lines.ToArray()).TrimEnd('\r', '\n') + "\r\n";
        }

        void DoUninstall() {
            string win64 = pathBox.Text.Trim();
            string resolved = ResolveWin64(win64);
            if (resolved != null) win64 = resolved;
            if (!Directory.Exists(win64)) return;

            string[] targets = {
                Path.Combine(win64, "ue4ss", "Mods", "AbyssMultiplayer"),
                Path.Combine(win64, "Mods", "AbyssMultiplayer")
            };
            bool removed = false;
            string eosConfigToPreserve = null;
            foreach (string target in targets) {
                string eosConfig = Path.Combine(target, "eos_config.ini");
                if (!File.Exists(eosConfig)) continue;
                string contents = File.ReadAllText(eosConfig, Encoding.UTF8);
                if (HasCompleteEosConfig(contents)) {
                    eosConfigToPreserve = contents;
                    break;
                }
                if (eosConfigToPreserve == null && HasAnyEosConfigValue(contents)) {
                    eosConfigToPreserve = contents;
                }
            }
            if (eosConfigToPreserve != null) {
                try {
                    SaveEosConfigBackup(eosConfigToPreserve);
                } catch (Exception ex) {
                    statusLabel.ForeColor = Color.Firebrick;
                    statusLabel.Text = "Uninstall stopped so EOS settings would not be lost: " + ex.Message;
                    return;
                }
            }
            foreach (string t in targets) {
                if (Directory.Exists(t)) {
                    Directory.Delete(t, true);
                    removed = true;
                }
            }

            string modsTxt = Path.Combine(win64, "ue4ss", "Mods", "mods.txt");
            if (File.Exists(modsTxt)) {
                var kept = new List<string>();
                foreach (string line in File.ReadAllLines(modsTxt)) {
                    string name;
                    string val;
                    if (TryParseModsTxtLine(line, out name, out val)
                        && string.Equals(name, "AbyssMultiplayer", StringComparison.OrdinalIgnoreCase)) {
                        continue;
                    }
                    kept.Add(line);
                }
                File.WriteAllText(modsTxt, string.Join("\r\n", kept.ToArray()) + "\r\n", new UTF8Encoding(false));
            }

            statusLabel.ForeColor = Color.DarkBlue;
            statusLabel.Text = removed
                ? (eosConfigToPreserve != null
                    ? "AbyssMultiplayer uninstalled cleanly. RE-UE4SS, other mods, and local EOS settings were kept."
                    : "AbyssMultiplayer uninstalled cleanly (RE-UE4SS v4 and other mods were kept).")
                : "AbyssMultiplayer was not found in that folder.";
        }

        static string EosConfigBackupPath() {
            string localAppData = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
            if (string.IsNullOrEmpty(localAppData)) {
                throw new InvalidOperationException("Could not locate the local application data folder for preserving EOS settings.");
            }
            return Path.Combine(localAppData, "AbyssMultiplayer", "eos_config.ini");
        }

        static void SaveEosConfigBackup(string contents) {
            if (!HasAnyEosConfigValue(contents)) return;
            string path = EosConfigBackupPath();
            Directory.CreateDirectory(Path.GetDirectoryName(path));
            File.WriteAllText(path, contents, new UTF8Encoding(false));
        }

        static bool HasAnyEosConfigValue(string contents) {
            return GetEosConfigValueCount(contents) > 0;
        }

        static bool HasCompleteEosConfig(string contents) {
            return GetEosConfigValueCount(contents) == 5;
        }

        static int GetEosConfigValueCount(string contents) {
            return GetConfiguredEosKeys(contents).Count;
        }

        static HashSet<string> GetConfiguredEosKeys(string contents) {
            var configured = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            if (string.IsNullOrEmpty(contents)) return configured;
            bool inEosSection = false;
            foreach (string rawLine in contents.Split(new[] { "\r\n", "\n" }, StringSplitOptions.None)) {
                string line = rawLine.Trim();
                if (line.Length == 0 || line.StartsWith(";") || line.StartsWith("#")) continue;
                if (line.StartsWith("[") && line.EndsWith("]")) {
                    inEosSection = string.Equals(line.Substring(1, line.Length - 2).Trim(), "EOS",
                                                  StringComparison.OrdinalIgnoreCase);
                    continue;
                }
                if (!inEosSection) continue;
                int equals = line.IndexOf('=');
                if (equals <= 0 || string.IsNullOrWhiteSpace(line.Substring(equals + 1))) continue;
                string key = line.Substring(0, equals).Trim();
                if (string.Equals(key, "ProductId", StringComparison.OrdinalIgnoreCase) ||
                    string.Equals(key, "SandboxId", StringComparison.OrdinalIgnoreCase) ||
                    string.Equals(key, "DeploymentId", StringComparison.OrdinalIgnoreCase) ||
                    string.Equals(key, "ClientId", StringComparison.OrdinalIgnoreCase) ||
                    string.Equals(key, "ClientSecret", StringComparison.OrdinalIgnoreCase)) {
                    configured.Add(key);
                }
            }
            return configured;
        }

        static void MoveDirectorySafe(string src, string dst) {
            try {
                Directory.Move(src, dst);
            } catch {
                CopyDirectory(src, dst);
                Directory.Delete(src, true);
            }
        }

        static void MergeDirectoryMissing(string src, string dst) {
            Directory.CreateDirectory(dst);
            foreach (string file in Directory.GetFiles(src)) {
                string destination = Path.Combine(dst, Path.GetFileName(file));
                if (File.Exists(destination)) {
                    File.Delete(file);
                    continue;
                }
                File.Copy(file, destination, false);
                File.Delete(file);
            }
            foreach (string directory in Directory.GetDirectories(src)) {
                string destination = Path.Combine(dst, Path.GetFileName(directory));
                if (Directory.Exists(destination)) {
                    MergeDirectoryMissing(directory, destination);
                } else {
                    MoveDirectorySafe(directory, destination);
                }
            }
            Directory.Delete(src, false);
        }

        static void CopyDirectory(string src, string dst) {
            Directory.CreateDirectory(dst);
            foreach (string f in Directory.GetFiles(src)) {
                File.Copy(f, Path.Combine(dst, Path.GetFileName(f)), true);
            }
            foreach (string d in Directory.GetDirectories(src)) {
                CopyDirectory(d, Path.Combine(dst, Path.GetFileName(d)));
            }
        }
    }
}
